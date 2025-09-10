#include "threads_master.h"

#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>

#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>
#include <commons/log.h>
#include <commons/collections/queue.h>

#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

/* Externs: las listas se DEFINEN en main.c */
extern t_list* g_workers;    // lista de t_worker*
extern t_dictionary* g_qc_by_sock;   // diccionario de t_qc_query*
extern t_dictionary* g_exec_by_worker; //En duda, lo pruebo como diccionario aparte de worker
extern t_queue* g_ready_fifo;


pthread_mutex_t mutex_workers  = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_qc_inbox = PTHREAD_MUTEX_INITIALIZER;
int next_query_id   = 0;

/* ========= Registro / limpieza ========= */

/* ========= WORKERS ========= */

int cantidad_workers(void) {
    pthread_mutex_lock(&mutex_workers);
    int n = g_workers ? list_size(g_workers) : 0;
    pthread_mutex_unlock(&mutex_workers);
    return n;
}

void registrar_worker(int sock, const char* ident, t_log* logger) {
    t_worker* w = malloc(sizeof *w);
    w->sock = sock;
    w->id   = ident ? strdup(ident) : strdup("worker");
    w->current_qid = -1;

    pthread_mutex_lock(&mutex_workers);
    if (!g_workers) g_workers = list_create();
    list_add(g_workers, w);
    int total = list_size(g_workers);
    pthread_mutex_unlock(&mutex_workers);

    log_info(logger, "## Se conecta el Worker %s - Cantidad total de Workers: %d", w->id, total);
}

void quitar_worker_por_sock(int sock) {
    pthread_mutex_lock(&mutex_workers);
    if (g_workers) {
        for (int i = 0; i < list_size(g_workers); ++i) {
            t_worker* w = list_get(g_workers, i);
            if (w->sock == sock) {
                list_remove(g_workers, i);
                free(w->id);
                free(w);
                break;
            }
        }
    }
    pthread_mutex_unlock(&mutex_workers);
}

/* ========= QUERYS ========= */

void registrar_qc_query(int qc_sock, const char* path, int prioridad, t_log* logger) {
    t_qc_query* q = malloc(sizeof *q);
    q->qc_sock   = qc_sock;
    q->path      = strdup(path);
    q->prioridad = prioridad;
    q->pc        = 0;

    pthread_mutex_lock(&mutex_qc_inbox);
    if (!g_qc_by_sock) g_qc_by_sock = dictionary_create();

    // 1) asignar ID dentro del lock (evita condiciones de carrera) es lo del valor autoincremental iniciado en 0
    q->query_id  = next_query_id++;

    // 2) clave = string del socket
    char keybuf[32];
    snprintf(keybuf, sizeof(keybuf), "%d", qc_sock);
    char* key = strdup(keybuf);              // heap para la key

    // 3) guardar en el diccionario
    dictionary_put(g_qc_by_sock, key, q);

    pthread_mutex_unlock(&mutex_qc_inbox);

    free(key); 

    int nmulti = cantidad_workers();
    log_info(logger,
        "## Se conecta un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d. Nivel multiprogramación %d",
        q->path, q->prioridad, q->query_id, nmulti);
}

void limpiar_qc_por_sock(int qc_sock) {
    pthread_mutex_lock(&mutex_qc_inbox);
    if (g_qc_by_sock) {
        char keybuf[32];
        snprintf(keybuf, sizeof(keybuf), "%d", qc_sock);

        /* dictionary_remove devuelve el valor y elimina la entrada */
        t_qc_query* q = dictionary_remove(g_qc_by_sock, keybuf);
        if (q) {
            free(q->path);
            free(q);
        }
    }
    pthread_mutex_unlock(&mutex_qc_inbox);
}

/* ========= BUSQUEDA DE QUERYS ========= */ 

t_qc_query* buscar_qc_por_sock(int qc_sock) {
    if (!g_qc_by_sock) return NULL;
    // OJO: dictionary_keys devuelve referencias a las keys; no las liberes
    t_list* keys = dictionary_keys(g_qc_by_sock);
    t_qc_query* res = NULL;
    for (int i = 0; i < list_size(keys); ++i) {
        const char* k = list_get(keys, i);
        t_qc_query* q = dictionary_get(g_qc_by_sock, k);
        if (q && q->qc_sock == qc_sock) { res = q; break; }
    }
    list_destroy(keys);
    return res;
}

t_qc_query* buscar_qc_por_id(int query_id) {
    if (!g_qc_by_sock) return NULL;
    t_list* keys = dictionary_keys(g_qc_by_sock);
    t_qc_query* res = NULL;
    for (int i = 0; i < list_size(keys); ++i) {
        const char* k = list_get(keys, i);
        t_qc_query* q = dictionary_get(g_qc_by_sock, k);
        if (q && q->query_id == query_id) { res = q; break; }
    }
    list_destroy(keys);
    return res;
}

/* ========= ASIGNACION DE QUERYS ========= */ 

void intentar_despachar(t_log* logger) {
    pthread_mutex_lock(&mutex_workers);
    pthread_mutex_lock(&mutex_qc_inbox);

    if (!g_ready_fifo || queue_is_empty(g_ready_fifo)) {
        pthread_mutex_unlock(&mutex_qc_inbox);
        pthread_mutex_unlock(&mutex_workers);
        return;
    }

    for (int i = 0; i < list_size(g_workers); ++i) {
        t_worker* w = list_get(g_workers, i);
        if (w->current_qid == -1 && !queue_is_empty(g_ready_fifo)) {
            t_qc_query* q = queue_pop(g_ready_fifo);
            if (!q) break;

            //enviar_ejecutar_query(w->sock, q->query_id, q->path, q->prioridad, q->pc, logger);  ME FALTA ESTA (Santi chad estuve 1 hora viendo por que no compilaba)
            w->current_qid = q->query_id;

            log_info(logger, "## Se envia la Query %d al Worker %s", q->query_id, w->id);
        }
    }

    pthread_mutex_unlock(&mutex_qc_inbox);
    pthread_mutex_unlock(&mutex_workers);
}

// BUSCA UN WORKER LIBRE Y CHEQUEA DE LA COLA DE READY (SOLO FIFO POR AHORA)

