#include <threads_master.h>
#include <externthreads.h>
#include <Planificadores.h>
#include "externplani.h"
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>

#include <commons/collections/list.h>
#include <commons/collections/queue.h>
#include <commons/collections/dictionary.h>
#include <commons/log.h>

#include <semaphore.h>
#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <stdbool.h>

/* ====== Externs existentes ====== */
extern t_log*        logger;

extern t_list*       g_workers;         // lista de (t_worker*)
extern t_list*       g_ready;           // lista READY
extern t_dictionary* g_exec_by_worker;  // key "<sock>", val (t_qc_query*)

extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_qc_inbox;
extern pthread_mutex_t mutex_ready;

/* Estos dos se DEFINEN acá (única definición) */
sem_t sem_worker_libre;
sem_t sem_query_ready;

/* Config del planificador (definidos en main.c) */
extern char* algoritmo;   // "FIFO" o "PRIORIDADES"
extern int   tiempo;      // TIEMPO_AGING en ms (0 = sin aging)

/* Funciones que expone externthreads.c */
extern t_qc_query* buscar_qc_por_id(int query_id);
extern void enviar_ejecutar_query(int sock, int qid, char* path, int pc);


/* ====== Utils simples ====== */
bool comparar_prioridades(void* a, void* b) {
    t_qc_query* qa = (t_qc_query*)a;
    t_qc_query* qb = (t_qc_query*)b;
    // true si 'a' debe ir antes que 'b' (0 = mayor prioridad)
    return qa->prioridad < qb->prioridad;
}

void ordenar_ready(void) {
    pthread_mutex_lock(&mutex_ready);
    if (g_ready && list_size(g_ready) > 1) {
        list_sort(g_ready, comparar_prioridades);
    }
    pthread_mutex_unlock(&mutex_ready);
}

/* ====== Aging thread ====== */
/* Baja en 1 (hasta 0) la prioridad de todas las READY cada 'tiempo' ms */
void* hilo_aging(void* _) {
    while (1) {
        usleep(tiempo * 1000); // TIEMPO_AGING ms -> microsegundos

        int hubo_cambio = 0;

        pthread_mutex_lock(&mutex_ready);
        for (int i = 0; i < list_size(g_ready); ++i) {
            t_qc_query* q = list_get(g_ready, i); // NO remueve; modifica in-place
            int old = q->prioridad;
            if (old > 0) {
                q->prioridad = old - 1; // no baja de 0
                hubo_cambio = 1;
                log_info(logger, "##%d Cambio de prioridad: %d -> %d (aging)",
                         q->query_id, old, q->prioridad);
            }
        }
        pthread_mutex_unlock(&mutex_ready);

        if (hubo_cambio) {
            ordenar_ready();
            // Disparar un “tick” del planificador de corto plazo
            sem_post(&sem_query_ready);
        }
    }
    return NULL;
}

/* ====== Inicialización del planificador ====== */
void iniciar_planificador(){
    g_ready = list_create();

    sem_init(&sem_worker_libre, 0, 0);
    sem_init(&sem_query_ready, 0, 0);

    // Hilo del planificador se crea en Planificadores.c (planificador())
    pthread_t hilo_pl;
    pthread_create(&hilo_pl, NULL, planificador, NULL);
    pthread_detach(hilo_pl);

    // Hilo de AGING: sólo si PRIORIDADES y TIEMPO_AGING > 0
    if (algoritmo && strcmp(algoritmo, "PRIORIDADES") == 0 && tiempo > 0) {
        pthread_t hilo_ag;
        pthread_create(&hilo_ag, NULL, hilo_aging, NULL);
        pthread_detach(hilo_ag);
    }
}

/* ====== Desalojo: Master -> Worker ====== */
/* Variante simple: sólo enviar el opcode si tu Worker espera leer un int */
void solicitar_desalojo(int worker_sock) {
    int opcode = DESALOJO; // asegurate de definirlo en op_code.h
    send(worker_sock, &opcode, sizeof(opcode), 0);
}


/* ====== Planificación: PRIORIDADES con desalojo ====== */
/* ====== Planificación: PRIORIDADES con desalojo ====== */
void intentar_despachar_prioridades(t_log* logger) {
    /* 0) Asegurá READY ordenada por prioridad ascendente (0 = mejor) */
        ordenar_ready();

        /* 1) Asignar READY -> Workers libres */
        pthread_mutex_lock(&mutex_workers);
        for (int i = 0; i < list_size(g_workers); ++i) {
        t_worker* w = list_get(g_workers, i);
        if (!w || w->current_qid != -1) continue; // Sigue si el worker está ocupado

        // Buscamos una query en READY (si hay)
        pthread_mutex_lock(&mutex_ready);
        t_qc_query* q = (!list_is_empty(g_ready)) ? list_remove(g_ready, 0) : NULL;
        pthread_mutex_unlock(&mutex_ready);

        if (!q) continue; // No hay (más) queries en READY

        // --- Despachar la query al worker libre ---
        enviar_ejecutar_query(w->sock, q->query_id, q->path, q->pc);
        w->current_qid = q->query_id;

            // Agregamos al diccionario de ejecución
            // (Protegemos con mutex_qc_inbox, según tu lógica de threads_master.c)
            pthread_mutex_lock(&mutex_qc_inbox);
        if (!g_exec_by_worker) g_exec_by_worker = dictionary_create();
        char keybuf[32]; snprintf(keybuf, sizeof keybuf, "%d", w->sock);
                /* Usamos strdup para la key, ya que dictionary_put no la copia */
        dictionary_put(g_exec_by_worker, strdup(keybuf), q); 
                pthread_mutex_unlock(&mutex_qc_inbox);

        log_info(logger, "## Se envía la Query %d (%d) al Worker %s",
        q->query_id, q->prioridad, w->id);
        }
        pthread_mutex_unlock(&mutex_workers);


        /* 2) Si todavía quedan READY y no hay workers libres, evaluar desalojo */
        pthread_mutex_lock(&mutex_ready);
        t_qc_query* mejor = (!list_is_empty(g_ready)) ? list_get(g_ready, 0) : NULL;
        pthread_mutex_unlock(&mutex_ready);
        if (!mejor) return; // No hay nada en READY, así que no hay nada para desalojar
        int peor_prio = -1;
        t_worker* victima = NULL;

            /* * Buscamos la víctima (peor prioridad en EXEC)
            * Lockeamos AMBOS mutex porque leemos g_workers y g_exec_by_worker
            */
        pthread_mutex_lock(&mutex_workers);
            pthread_mutex_lock(&mutex_qc_inbox); 

        for (int i = 0; i < list_size(g_workers); ++i) {
        t_worker* w = list_get(g_workers, i);
        if (!w || w->current_qid == -1 || w->siendo_desalojado) continue; // solo workers en ejecución

                // --- Búsqueda Eficiente usando el diccionario de ejecución ---
            char keybuf[32]; 
            snprintf(keybuf, sizeof keybuf, "%d", w->sock);
        t_qc_query* qexec = dictionary_get(g_exec_by_worker, keybuf);
            // -----------------------------------------------------------

        if (!qexec) {
                    log_warning(logger, "Inconsistencia: Worker %s (sock %d) figura con qid %d pero no está en g_exec_by_worker", w->id, w->sock, w->current_qid);
                    continue;
                }

        if (qexec->prioridad > peor_prio) {
        peor_prio = qexec->prioridad;
        victima = w;
        }
        }
        pthread_mutex_unlock(&mutex_qc_inbox); 
        pthread_mutex_unlock(&mutex_workers);


            /* 3) Si encontramos una víctima y la mejor de READY es mejor... desalojamos */
        if (victima && mejor->prioridad < peor_prio) {
        pthread_mutex_lock(&mutex_workers);
        victima->siendo_desalojado = true;
        pthread_mutex_unlock(&mutex_workers);    
        log_info(logger, "## Se desaloja la Query %d (%d) del Worker %s - Motivo: PRIORIDAD",
        victima->current_qid, peor_prio, victima->id);
        solicitar_desalojo(victima->sock);
        /* * Cuando el Worker responda con OP_WORKER_DESALOJADO:
        * - El handler en threads_master.c deberá:
        * - Actualizar q->pc
        * - Remover el mapping de g_exec_by_worker
        * - Marcar el worker como libre (w->current_qid = -1)
        * - Reencolar la query (q) en g_ready
        * - postear sem_worker_libre y sem_query_ready
        */
        }
        }