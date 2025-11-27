#include "threads_master.h"
#include <externthreads.h>
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>
#include <commons/collections/list.h>
#include <commons/log.h>
#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <semaphore.h>
#include <commons/collections/dictionary.h>
#include <commons/collections/queue.h>

extern sem_t sem_worker_libre;
extern sem_t sem_query_ready;
extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_qc_inbox;
extern pthread_mutex_t mutex_ready;

extern t_list*       g_workers;         // lista de (t_worker*)
extern t_dictionary* g_exec_by_worker;  // key "<sock>", val (t_qc_query*)
extern t_dictionary* g_qc_by_sock; 
extern t_list* g_ready;

/* ========= Handler por cliente ========= */

void* atender_cliente(void* arg) {
    t_args_cliente* a = (t_args_cliente*)arg;
    int   sock   = a->socket_cliente;
    t_log* logger = a->logger;
    free(a);

    int rol = 0; // 0 desconocido, 1 worker, 2 qc

    while (1) {
        int op = recibir_operacion(sock, logger);
        
        if (op == -1) {
            if (rol == 2) {
                // === Desconexión de Query Control ===
                // 1) obtener su query
                t_qc_query* q = buscar_qc_por_sock(sock);
                if (q) {
                    // 2) ver si está en READY (removerla y finalizarla) o en EXEC (desalojar EXIT)
                    int estaba_en_ready = 0;

                    pthread_mutex_lock(&mutex_ready);
                    if (g_ready && !list_is_empty(g_ready)) {
                        for (int i = 0; i < list_size(g_ready); ++i) {
                            t_qc_query* q2 = list_get(g_ready, i);
                            if (q2 == q) {
                                list_remove(g_ready, i);
                                estaba_en_ready = 1;
                                break;
                            }
                        }
                    }
                    pthread_mutex_unlock(&mutex_ready);

                   if (estaba_en_ready) {
                        // 1. Guardamos los datos en variables locales antes de borrar
                        int qid_log = q->query_id;
                        int prio_log = q->prioridad;

                        // -> EXIT directa (se libera la query)
                        pthread_mutex_lock(&mutex_qc_inbox);
                        char k2[32]; snprintf(k2, sizeof k2, "%d", q->qc_sock);
                        t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                        pthread_mutex_unlock(&mutex_qc_inbox);
                        
                        // 2. Liberamos la memoria
                        if (gone) { free(gone->path); free(gone); }

                        // 3. Usamos las variables locales en el Log
                        log_info(logger, "## Se desconecta un Query Control. Se finaliza la Query %d con prioridad %d. Nivel multiprocesamiento %d",
                                qid_log, prio_log, cantidad_workers());

                        // no hay worker que liberar; pero puede haber otras READY
                        sem_post(&sem_query_ready);
                    } else {
                        // -> Estaba en EXEC: pedir DESALOJO_EXIT al Worker que la ejecuta
                        int worker_sock_de_q = -1;
                        pthread_mutex_lock(&mutex_workers);
                        for (int i = 0; i < list_size(g_workers); ++i) {
                            t_worker* w = list_get(g_workers, i);
                            if (w && w->current_qid == q->query_id) {
                                worker_sock_de_q = w->sock;
                                break;
                            }
                        }
                        pthread_mutex_unlock(&mutex_workers);

                        if (worker_sock_de_q != -1) {
                            
                            // === CORRECCIÓN AQUÍ ===
                            // 1. Limpiamos el diccionario YA MISMO para que el planificador no lea basura
                            pthread_mutex_lock(&mutex_qc_inbox);
                            if (g_exec_by_worker) {
                                char kb[32]; snprintf(kb, sizeof kb, "%d", worker_sock_de_q);
                                dictionary_remove(g_exec_by_worker, kb); // Sacamos la referencia a la query que vamos a borrar
                            }
                            pthread_mutex_unlock(&mutex_qc_inbox);
                            // ========================

                            q->finalizar_ejecucion = true;
                            // 2. Enviamos desalojo por cancelación
                            int opcode = DESALOJO_EXIT; 
                            send(worker_sock_de_q, &opcode, sizeof(opcode), 0);

                            log_info(logger, "## Se desconecta un Query Control. Se desaloja la Query %d (%d) del Worker %d - Motivo: DESCONEXION",
                                    q->query_id, q->prioridad, worker_sock_de_q);
                            
                        } else {
                            // No estaba en READY ni encontramos quién la ejecuta (caso borde): liberala por las dudas
                            pthread_mutex_lock(&mutex_qc_inbox);
                            char k2[32]; snprintf(k2, sizeof k2, "%d", q->qc_sock);
                            t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                            pthread_mutex_unlock(&mutex_qc_inbox);
                            if (gone) { free(gone->path); free(gone); }
                        }
                    }
                }

                // cerrar socket QC
                close(sock);
                break;
            }
            else if (rol == 1) {
                // === Desconexión de Worker ===
                // Antes de quitarlo, veamos si estaba ejecutando algo para notificar al QC
                int qid_exec = -1;
                t_qc_query* qexec = NULL;

                // Recuperar query en ejecución via g_exec_by_worker
                pthread_mutex_lock(&mutex_qc_inbox);
                if (g_exec_by_worker) {
                    char kb[32]; snprintf(kb, sizeof kb, "%d", sock);
                    qexec = dictionary_remove(g_exec_by_worker, kb); // no libera q
                }
                pthread_mutex_unlock(&mutex_qc_inbox);

                if (!qexec) {
                    // fallback: buscar por current_qid en la lista de workers (si aún está)
                    pthread_mutex_lock(&mutex_workers);
                    for (int i = 0; i < list_size(g_workers); ++i) {
                        t_worker* w = list_get(g_workers, i);
                        if (w && w->sock == sock) { qid_exec = w->current_qid; break; }
                    }
                    pthread_mutex_unlock(&mutex_workers);
                    if (qid_exec != -1) qexec = buscar_qc_por_id(qid_exec);
                } else {
                    qid_exec = qexec->query_id;
                }

                // Quitar worker de la lista
                quitar_worker_por_sock(sock);

                // Si había query ejecutándose, notificar al QC y finalizar
                if (qexec) {
                    if (qexec->qc_sock > 0) {
                        // Podrías definir un opcode específico de "worker caído".
                        // Si no, reutilizamos FIN_QUERY (sin payload) para cerrar el QC-side.
                        t_paquete *p = malloc(sizeof *p);
                        p->codigo_operacion = FIN_QUERY;
                        p->buffer = malloc(sizeof *p->buffer);
                        p->buffer->size = 0;
                        p->buffer->stream = NULL;
                        int total = p->buffer->size + 2*sizeof(int);
                        void *ser = serializar_paquete(p, total);
                        send(qexec->qc_sock, ser, total, 0);
                        free(ser);
                        eliminar_paquete(p);
                    }

                    // Eliminar del diccionario de QC y liberar
                    pthread_mutex_lock(&mutex_qc_inbox);
                    char k2[32]; snprintf(k2, sizeof k2, "%d", qexec->qc_sock);
                    t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                    pthread_mutex_unlock(&mutex_qc_inbox);
                    if (gone) { free(gone->path); free(gone); }

                    log_info(logger, "## Se desconecta el Worker %d - Se finaliza la Query %d - Cantidad total de Workers: %d",
                            sock, qid_exec, cantidad_workers());
                } else {
                    log_info(logger, "## Se desconecta el Worker %d - Cantidad total de Workers: %d",
                            sock, cantidad_workers());
                }

                // Habilitar nueva planificación (puede haber READY esperando)
                sem_post(&sem_worker_libre);
                sem_post(&sem_query_ready);

                close(sock);
                break;
            }

            // rol desconocido: cerrá y salí
            close(sock);
            break;
        }


        switch (op) {

            /* ---- WORKER: handshake + registro ---- */
            case HANDSHAKE_MASTER: {
                rol = 1;
                char* ident = recibir_nombre(sock, logger);   // utils
                if (!ident) {
                    // no registramos nada si el handshake falló
                    break;
                }
                registrar_worker(sock, ident, logger);
                free(ident); // lo alocó utils
                break;
            }

            /* ---- QUERY CONTROL: llegada de path y prioridad ---- */
            case OP_PATH_PRIORIDAD: {
                rol = 2;

                t_list* items = recibir_paquete(sock);
                if (!items || list_size(items) < 2) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_info(logger, "OP_PATH_PRIORIDAD inválido (fd=%d)", sock);
                    break;
                }

                char* path_in = list_get(items, 0);   // heap; con '\0'
                int*  prio_in = list_get(items, 1);   // heap; sizeof(int)

                int prioridad = (prio_in ? *prio_in : 0);
                if (prioridad < 0) prioridad = 0;     // por las dudas

                registrar_qc_query(sock, path_in, prioridad, logger);

                // liberar items (NO liberes path_in ni prio_in aparte; ya los libera esta función)
                list_destroy_and_destroy_elements(items, free);
                break;
            }

            
            // EN ESTE CASE RECIBIMOS LAS LECTURAS DEL WORKER Y SE LAS PASAMOS AL QUERY
           
            case OP_WORKER_LECTURA: {
                // 1. Recibir el paquete del Worker
                // Estructura esperada: [0:QID, 1:SIZE, 2:DATOS, 3:FILE, 4:TAG]
                t_list* items = recibir_paquete(sock);
                
                // Validamos que lleguen los 5 elementos
                if (!items || list_size(items) < 5) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_error(logger, "OP_WORKER_LECTURA incompleto (sock=%d)", sock);
                    break;
                }

                // 2. Desempaquetar los datos
                int* pqid = (int*) list_get(items, 0);
                int* psize = (int*) list_get(items, 1);
                void* contenido_crudo = list_get(items, 2);
                char* nombre_archivo = (char*) list_get(items, 3);
                char* nombre_tag = (char*) list_get(items, 4);

                int qid = pqid ? *pqid : -1;
                int tam_contenido = psize ? *psize : 0;

                // 3. Buscar el Query Control (QC) correspondiente
                t_qc_query* q = buscar_qc_por_id(qid);
                
                if (!q || q->qc_sock <= 0) {
                    log_warning(logger, "Lectura QID %d huérfana (QC desconectado).", qid);
                    list_destroy_and_destroy_elements(items, free);
                    break;
                }

                // --- EL FIX PARA EL STRING ---
                // Creamos un buffer de tamaño + 1 para agregar el caracter nulo
                char* contenido_final = malloc(tam_contenido + 1);
                memcpy(contenido_final, contenido_crudo, tam_contenido);
                contenido_final[tam_contenido] = '\0'; // <--- ESTO ARREGLA LA BASURA VISUAL
                // -----------------------------

                // 4. Armar paquete para el QC: [FILE, TAG, CONTENIDO]
                t_paquete* p = malloc(sizeof(t_paquete));
                p->codigo_operacion = OP_QC_RECIBE_LECTURA;
                crear_buffer(p);

                // Agregamos en orden
                agregar_a_paquete(p, nombre_archivo, strlen(nombre_archivo) + 1);
                agregar_a_paquete(p, nombre_tag, strlen(nombre_tag) + 1);
                agregar_a_paquete(p, contenido_final, tam_contenido + 1); 

                // 5. Enviar al QC
                enviar_paquete(p, q->qc_sock);

                // --- 6. LOG OBLIGATORIO CON WORKER ID ---
                // Buscamos el ID del Worker usando el socket
                char* id_worker_log = NULL;
                
                pthread_mutex_lock(&mutex_workers);
                if (g_workers) {
                    for (int i = 0; i < list_size(g_workers); ++i) {
                        t_worker* w = list_get(g_workers, i);
                        if (w && w->sock == sock) { 
                            if (w->id) id_worker_log = strdup(w->id);
                            break; 
                        }
                    }
                }
                pthread_mutex_unlock(&mutex_workers);

                if (id_worker_log) {
                    log_info(logger, "## Se envía un mensaje de lectura de la Query %d en el Worker %s al Query Control", qid, id_worker_log);
                    free(id_worker_log);
                } else {
                    log_info(logger, "## Se envía un mensaje de lectura de la Query %d en el Worker (Sock %d) al Query Control", qid, sock);
                }
                // ----------------------------------------

                // 7. Limpieza de memoria
                free(contenido_final); // Liberamos el buffer temporal que creamos
                eliminar_paquete(p);   // Liberamos el paquete enviado
                list_destroy_and_destroy_elements(items, free); // Liberamos lo recibido del worker
                break;
            }
            
            
            // ACA MARCAMOS EL WORKER LIBRE Y LIBERAMOS LA QUERY
            case OP_WORKER_FIN_QUERY: {
                // Worker -> Master: [ qid(int), pc(int) ]
                t_list* items = recibir_paquete(sock);
                if (!items || list_size(items) < 2) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_error(logger, "FIN_QUERY invalido desde worker %d", sock);
                    // igual liberamos el worker:
                    pthread_mutex_lock(&mutex_workers);
                    if (g_workers) {
                        for (int i = 0; i < list_size(g_workers); ++i) {
                            t_worker* w = list_get(g_workers, i);
                            if (w && w->sock == sock) { 
                                w->current_qid = -1; 
                                break; 
                            }
                        }
                    }
                    pthread_mutex_unlock(&mutex_workers);
                    sem_post(&sem_worker_libre);
                    sem_post(&sem_query_ready);
                    
                    break;
                }

                int* pqid = list_get(items, 0);
                int* ppc  = list_get(items, 1);
                int qid = pqid ? *pqid : -1;
                int pc  = ppc  ? *ppc  : 0;

                // buscá la query por qid (en g_qc_by_sock)
                t_qc_query* q = buscar_qc_por_id(qid);
                if (q) q->pc = pc;

                // sacá la entrada de ejecución worker->query (si la llevás)
                pthread_mutex_lock(&mutex_qc_inbox);
                if (g_exec_by_worker) {
                    char kb[32]; snprintf(kb, sizeof kb, "%d", sock);
                    dictionary_remove(g_exec_by_worker, kb); // no libera q
                }
                pthread_mutex_unlock(&mutex_qc_inbox);

                // enviar FIN_QUERY al Query Control (solo opcode, sin payload)
                if (q && q->qc_sock > 0) {
                    t_paquete *p = malloc(sizeof *p);
                    p->codigo_operacion = FIN_QUERY;
                    p->buffer = malloc(sizeof *p->buffer);
                    p->buffer->size = 0;
                    p->buffer->stream = NULL;

                    int total = p->buffer->size + 2*sizeof(int);
                    void *ser = serializar_paquete(p, total);

                    // enviar todo el paquete (por si send es parcial)
                    size_t off = 0;
                    while (off < (size_t)total) {
                        ssize_t s = send(q->qc_sock, (char*)ser + off, (size_t)total - off, 0);
                        if (s <= 0) break;
                        off += (size_t)s;
                    }

                    free(ser);
                    eliminar_paquete(p);
                    log_info(logger, "## FIN_QUERY enviado a QC (sock=%d) para qid=%d (pc=%d)", q->qc_sock, qid, pc);
                } else {
                    log_warning(logger, "FIN_QUERY de worker %d: qid=%d no encontrado en g_qc_by_sock", sock, qid);
                }

                char* id_worker_log = NULL;

                // marcar el Worker como libre
                pthread_mutex_lock(&mutex_workers);
                if (g_workers) {
                    for (int i = 0; i < list_size(g_workers); ++i) {
                        t_worker* w = list_get(g_workers, i);
                        if (w && w->sock == sock) { 
                            w->current_qid = -1; 
                            break; 
                        }
                    }
                }
                pthread_mutex_unlock(&mutex_workers);

                if (id_worker_log) {
                    log_info(logger, "## Se terminó la Query %d en el Worker %s", qid, id_worker_log);
                    free(id_worker_log); // Liberamos la copia
                } else {
                    // Fallback por si no se encontró el ID (raro)
                    log_info(logger, "## Se terminó la Query %d en el Worker (Sock %d)", qid, sock);
                }

                sem_post(&sem_worker_libre);
                sem_post(&sem_query_ready);

                // liberar la query del diccionario (EXIT)
                if (q) {
                    pthread_mutex_lock(&mutex_qc_inbox);
                    char k2[32]; snprintf(k2, sizeof k2, "%d", q->qc_sock);
                    t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                    pthread_mutex_unlock(&mutex_qc_inbox);
                    if (gone) { 
                        free(gone->path); 
                        free(gone); 
                    }
                }

                list_destroy_and_destroy_elements(items, free);
                break;
            }

            case DESALOJO_RESPUESTA_OK: { 
                //Worker te envía: [ qid(int), pc(int) ]
                t_list* items = recibir_paquete(sock);
                
                // --- ¡ESTO ES LO QUE FALTABA! ---
                if (!items || list_size(items) < 2) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_error(logger, "DESALOJO_RESPUESTA_OK inválido (worker sock=%d)", sock);
                    
                    // AUNQUE FALLE, hay que liberar el worker para no bloquearlo
                    pthread_mutex_lock(&mutex_workers);
                    for (int i = 0; i < list_size(g_workers); ++i) {
                        t_worker* w = list_get(g_workers, i);
                        if (w && w->sock == sock) { 
                            w->current_qid = -1; 
                            w->siendo_desalojado = false; 
                            break; 
                        }
                    }
                    pthread_mutex_unlock(&mutex_workers);
                    sem_post(&sem_worker_libre); // Avisamos que *un* worker se liberó
                    sem_post(&sem_query_ready);  // Tick por si acaso
                    break;
                }

                int* pqid = list_get(items, 0);
                int* ppc  = list_get(items, 1);
                
                
                int qid = pqid ? *pqid : -1;
                int pc  = ppc  ? *ppc  : 0;
                


                // 1. Buscar la query por qid (esto ahora compila)
                t_qc_query* q = buscar_qc_por_id(qid);
                
                if (q) {
                    q->pc = pc; // Actualizamos PC siempre por las dudas

                    // --- AQUÍ ESTÁ LA MAGIA ---
                    if (q->finalizar_ejecucion) {
                        // CASO A: La query estaba marcada para morir (QC desconectado)
                        log_info(logger, "## Query %d desalojada por desconexión. SE ELIMINA DEFINITIVAMENTE.", qid);
                        
                        // Eliminar de g_qc_by_sock y liberar memoria
                        pthread_mutex_lock(&mutex_qc_inbox);
                        char k2[32]; snprintf(k2, sizeof k2, "%d", q->qc_sock);
                        t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                        pthread_mutex_unlock(&mutex_qc_inbox);
                        
                        if (gone) { free(gone->path); free(gone); }

                        // NO la agregamos a READY.
                    } 
                    else {
                        // CASO B: Fue un desalojo normal por prioridad
                        pthread_mutex_lock(&mutex_ready);
                        list_add(g_ready, q); 
                        pthread_mutex_unlock(&mutex_ready);
                        // log_info(logger, "## Query %d reencolada en READY", qid);
                    }
                } else {
                    log_warning(logger, "DESALOJO_RESPUESTA_OK: qid=%d no encontrado", qid);
                }

                // Limpieza del diccionario de ejecución (por si quedó algo sucio)
                pthread_mutex_lock(&mutex_qc_inbox);
                if (g_exec_by_worker) {
                    char kb[32]; snprintf(kb, sizeof kb, "%d", sock);
                    dictionary_remove(g_exec_by_worker, kb); 
                }
                pthread_mutex_unlock(&mutex_qc_inbox);

                // Liberar Worker y resetear flag
                pthread_mutex_lock(&mutex_workers);
                for (int i = 0; i < list_size(g_workers); ++i) {
                    t_worker* w = list_get(g_workers, i);
                    if (w && w->sock == sock) { 
                        w->current_qid = -1; 
                        w->siendo_desalojado = false; 
                        break; 
                    }
                }
                pthread_mutex_unlock(&mutex_workers);
                
                // Avisar al planificador
                sem_post(&sem_worker_libre); 
                sem_post(&sem_query_ready); 
                
                list_destroy_and_destroy_elements(items, free);
                break;
            }

            // ACA LLEGA SI HAY UN ERROR IRRECUPERABLE (File no existe, sin espacio, etc.)
            case WTF_ERROR: {
                // Worker -> Master: [ qid(int), pc(int) ]
                t_list* items = recibir_paquete(sock);
                
                // Validación básica del paquete
                if (!items || list_size(items) < 2) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_error(logger, "WTF_ERROR inválido desde worker %d", sock);

                    // Aún si es inválido, liberamos al worker para que no quede bloqueado
                    pthread_mutex_lock(&mutex_workers);
                    if (g_workers) {
                        for (int i = 0; i < list_size(g_workers); ++i) {
                            t_worker* w = list_get(g_workers, i);
                            if (w && w->sock == sock) {
                                w->current_qid = -1;
                                break; 
                            }
                        }
                    }
                    pthread_mutex_unlock(&mutex_workers);
                    sem_post(&sem_worker_libre);
                    sem_post(&sem_query_ready);
                    break;
                }

                int* pqid = list_get(items, 0);
                int* ppc  = list_get(items, 1);
                int qid = pqid ? *pqid : -1;
                // int pc  = ppc  ? *ppc  : 0; // El PC ya no importa tanto porque se muere, pero sirve para log

                // 1) Obtener la query (para saber a qué QC avisarle)
                t_qc_query* q = buscar_qc_por_id(qid);

                // 2) Eliminar la entrada de ejecución worker->query
                pthread_mutex_lock(&mutex_qc_inbox);
                if (g_exec_by_worker) {
                    char kexec[32]; snprintf(kexec, sizeof kexec, "%d", sock);
                    dictionary_remove(g_exec_by_worker, kexec); // solo saca la referencia
                }
                pthread_mutex_unlock(&mutex_qc_inbox);

                // 3) Notificar al Query Control que hubo un ERROR FATAL
                if (q && q->qc_sock > 0) {
                    // Usamos FIN_ERROR 
                    // Lo importante es que el QC sepa que tiene que dejar de esperar.
                    t_paquete *p = malloc(sizeof *p);
                    p->codigo_operacion = FIN_ERROR; // 
                    p->buffer = malloc(sizeof *p->buffer);
                    p->buffer->size = 0;
                    p->buffer->stream = NULL;

                    int total = p->buffer->size + 2*sizeof(int);
                    void *ser = serializar_paquete(p, total);

                    // Envío robusto
                    size_t off = 0;
                    while (off < (size_t)total) {
                        ssize_t s = send(q->qc_sock, (char*)ser + off, (size_t)total - off, 0);
                        if (s <= 0) break;
                        off += (size_t)s;
                    }

                    free(ser);
                    eliminar_paquete(p);
                    log_error(logger, "## Query %d finalizada por ERROR en Worker %d. Notificado al QC.", qid, sock);
                } else {
                    log_warning(logger, "WTF_ERROR en QID %d pero no se encontró QC activo.", qid);
                }

                // 4) Marcar el Worker como libre
                pthread_mutex_lock(&mutex_workers);
                if (g_workers) {
                    for (int i = 0; i < list_size(g_workers); ++i) {
                        t_worker* w = list_get(g_workers, i);
                        if (w && w->sock == sock) { 
                            w->current_qid = -1; 
                            break; 
                        }
                    }
                }
                pthread_mutex_unlock(&mutex_workers);
                
                // 5) Avisar al planificador (se libera un recurso)
                sem_post(&sem_worker_libre);
                sem_post(&sem_query_ready);

                // 6) ELIMINAR LA QUERY (En vez de reencolarla) -> EXIT
                if (q) {
                    pthread_mutex_lock(&mutex_qc_inbox);
                    char k2[32]; snprintf(k2, sizeof k2, "%d", q->qc_sock);
                    t_qc_query* gone = dictionary_remove(g_qc_by_sock, k2);
                    pthread_mutex_unlock(&mutex_qc_inbox);
                    
                    if (gone) {
                        free(gone->path);
                        free(gone);
                    }
                }

                list_destroy_and_destroy_elements(items, free);
                break;
            }


            default:{
                // Por ahora ignoramos otros opcodes (se agregarán con el planificador)
                break;
            }
                
        }
    }

    return NULL;
}

/* ========= Aceptor principal ========= */

void iniciar_servidores(int puerto, t_log* logger) {
 
    int sock_srv = iniciar_servidor(puerto, logger);
    if (sock_srv < 0) {
        log_error(logger, "Master: no se pudo abrir el puerto %d", puerto);
        return;
    }
    log_info(logger, "Master escuchando en puerto %d ...", puerto);

    while (1) {
        int sock_cli = esperar_cliente(sock_srv, logger);
        if (sock_cli < 0) {
            if (errno == EINTR) continue;
            log_error(logger, "Master: error aceptando cliente");
            continue;
        }

        pthread_t th;
        t_args_cliente* args = malloc(sizeof *args);
        args->socket_cliente = sock_cli;
        args->logger = logger;
        pthread_create(&th, NULL, atender_cliente, args);
        pthread_detach(th);
    }
}
