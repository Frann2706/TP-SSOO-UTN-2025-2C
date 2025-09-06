#include "threads_master.h"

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

/* Externs: las listas se DEFINEN en main.c */
extern t_list* g_workers;    // lista de t_worker*
extern t_list* g_qc_inbox;   // lista de t_qc_query*




pthread_mutex_t mutex_workers  = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_qc_inbox = PTHREAD_MUTEX_INITIALIZER;
int next_query_id   = 0;

/* ========= Registro / limpieza ========= */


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

void registrar_qc_query(int qc_sock, const char* path, int prioridad, t_log* logger) {
    t_qc_query* q = malloc(sizeof *q);
    q->qc_sock   = qc_sock;
    q->path      = strdup(path);
    q->prioridad = prioridad;
    q->query_id  = next_query_id++;

    pthread_mutex_lock(&mutex_qc_inbox);
    if (!g_qc_inbox) g_qc_inbox = list_create();
    list_add(g_qc_inbox, q);
    pthread_mutex_unlock(&mutex_qc_inbox);

    int nmulti = cantidad_workers();
    log_info(logger,
        "## Se conecta un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d. Nivel multiprogramación %d",
        q->path, q->prioridad, q->query_id, nmulti);
}

void limpiar_qc_por_sock(int qc_sock) {
    pthread_mutex_lock(&mutex_qc_inbox);
    if (g_qc_inbox) {
        for (int i = list_size(g_qc_inbox) - 1; i >= 0; --i) {
            t_qc_query* q = list_get(g_qc_inbox, i);
            if (q->qc_sock == qc_sock) {
                list_remove(g_qc_inbox, i);
                free(q->path);
                free(q);
            }
        }
    }
    pthread_mutex_unlock(&mutex_qc_inbox);
}