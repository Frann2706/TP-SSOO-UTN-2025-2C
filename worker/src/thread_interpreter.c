#include "thread_interpreter.h"
#include <worker.h>
#include <thread_listener.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <semaphore.h>
#include <commons/string.h>
#include <op_code.h>
#include <protocolo.h>
#include <signal.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>

extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
extern int tam_memoria;
extern int retardo_memoria;
extern char* algoritmo;
extern char* path_queries;

extern sem_t sem_execute;
extern volatile sig_atomic_t flag_desalojo_atomico;

extern pthread_mutex_t mutex_query;

extern t_query query;

void* thread_interpreter(void* arg){
    while (1){
        log_info(logger, "dale wacho, cuanto falta?");
        sem_wait(&sem_execute);

        pthread_mutex_lock(&mutex_query);
        int   qid  = query.qid;
        char* path = strdup(query.path_query);
        int   pc_inicial = query.pc;
        pthread_mutex_unlock(&mutex_query);

        t_query_data* my_query = query_data_cargar_simple(qid, path, logger);
        if (!my_query || !my_query->instrucciones) {
            log_error(logger, "No pude preparar Query %d (%s)", qid, path);
            free(path);

            // mandar WTF_ERROR o lo que uses
            t_paquete *p = malloc(sizeof(t_paquete));
            p->codigo_operacion = WTF_ERROR;
            crear_buffer(p);
            cargar_int_buffer(p->buffer, qid);
            cargar_int_buffer(p->buffer, pc_inicial);
            enviar_paquete(p, socket_master);
            eliminar_paquete(p);

            if (my_query) free_query_data(my_query);
            continue;
        }

        int total = list_size(my_query->instrucciones);
        log_info(logger, "Query %d: total de instrucciones = %d, pc_inicial = %d",
                 qid, total, pc_inicial);

        if (pc_inicial < 0 || pc_inicial >= total) {
            log_warning(logger, "PC %d fuera de rango (total=%d). Aviso fin.", pc_inicial, total);

            t_paquete *p = malloc(sizeof(t_paquete));
            p->codigo_operacion = WTF_ERROR;
            crear_buffer(p);
            cargar_int_buffer(p->buffer, qid);
            cargar_int_buffer(p->buffer, pc_inicial);
            enviar_paquete(p, socket_master);
            eliminar_paquete(p);

            free(path);
            free_query_data(my_query);
            continue;
        }

        while (pc_inicial < total) {

            if (flag_desalojo_atomico) {

                memoria_flush_todos(qid);

                log_info(logger, "## Query %d: Desalojada por pedido del Master", qid);

                t_paquete* paquete = malloc(sizeof(t_paquete));
                paquete->codigo_operacion = DESALOJO_RESPUESTA_OK;
                crear_buffer(paquete); 
                cargar_int_buffer(paquete->buffer, qid);
                cargar_int_buffer(paquete->buffer, pc_inicial);
                enviar_paquete(paquete, socket_master);
                eliminar_paquete(paquete);

                flag_desalojo_atomico = 0;
                free(path);
                free_query_data(my_query);
                break;
            }

            char* linea = list_get(my_query->instrucciones, pc_inicial);

            int wa_hapen = ejecutar_instruccion(qid, linea, logger, pc_inicial);

            if (wa_hapen != 1 && wa_hapen != 0){
                t_paquete *p = malloc(sizeof(t_paquete));
                p->codigo_operacion = FIN_ERROR;
                crear_buffer(p); 
                cargar_int_buffer(p->buffer, qid);
                cargar_int_buffer(p->buffer, wa_hapen);
                enviar_paquete(p, socket_master);
                eliminar_paquete(p);

                free(path);
                free_query_data(my_query);
                break;
            }

            if (wa_hapen == 1){
                log_info(logger, "Llegamos a EXIT");

                t_paquete* paquete = malloc(sizeof(t_paquete));
                paquete->codigo_operacion = OP_WORKER_FIN_QUERY;
                crear_buffer(paquete);
                cargar_int_buffer(paquete->buffer, qid);
                cargar_int_buffer(paquete->buffer, pc_inicial);
                enviar_paquete(paquete, socket_master);
                eliminar_paquete(paquete);

                free(path);
                free_query_data(my_query);
                break;
            }

            pc_inicial++;

            if (pc_inicial >= total) {
                // Si llegaste al final sin EXIT explícito, podés decidir qué hacer.
                // Por ahora, lo tratamos como fin normal:
                t_paquete* paquete = malloc(sizeof(t_paquete));
                paquete->codigo_operacion = OP_WORKER_FIN_QUERY;
                crear_buffer(paquete);
                cargar_int_buffer(paquete->buffer, qid);
                cargar_int_buffer(paquete->buffer, pc_inicial);
                enviar_paquete(paquete, socket_master);
                eliminar_paquete(paquete);

                free(path);
                free_query_data(my_query);
                break;
            }

            if (flag_desalojo_atomico){
                memoria_flush_todos(qid);
                log_info(logger, "## Query <%d>: Desalojada por pedido del Master", qid);

                t_paquete* paquete = malloc(sizeof(t_paquete));
                paquete->codigo_operacion = DESALOJO_RESPUESTA_OK;
                crear_buffer(paquete); 
                cargar_int_buffer(paquete->buffer, qid);
                cargar_int_buffer(paquete->buffer, pc_inicial);
                enviar_paquete(paquete, socket_master);
                eliminar_paquete(paquete);

                flag_desalojo_atomico = 0;
                free(path);
                free_query_data(my_query);
                break;
            }
        }
    }
    return NULL;
}
