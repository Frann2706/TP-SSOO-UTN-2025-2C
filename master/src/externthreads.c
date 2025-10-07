#include <threads_master.h>
#include "externthreads.h"
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>

#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>
#include <commons/log.h>
#include <commons/collections/queue.h>
#include <semaphore.h>
#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

/* Externs: las listas se DEFINEN en main.c */
extern t_list* g_workers;    // lista de t_worker*
extern t_dictionary* g_qc_by_sock;   // diccionario de t_qc_query*
extern t_dictionary* g_exec_by_worker; //En duda, lo pruebo como diccionario aparte de worker
extern t_list* g_ready;

extern sem_t sem_worker_libre;
extern sem_t sem_query_ready;

pthread_mutex_t mutex_workers  = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_qc_inbox = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_ready = PTHREAD_MUTEX_INITIALIZER;

int next_query_id   = 0;

/* ========= Registro / limpieza ========= */

/* ========= WORKERS ========= */

int cantidad_workers(void) {
    pthread_mutex_lock(&mutex_workers);
    int n = list_size(g_workers);
    pthread_mutex_unlock(&mutex_workers);
    return n;
}


void registrar_worker(int sock, char* ident, t_log* logger) {
    if (!g_workers) g_workers = list_create();
    t_worker* w = malloc(sizeof *w);
    w->sock = sock;
    w->id = strdup(ident ? ident : "worker");
    w->current_qid = -1;
    list_add(g_workers, w);
    sem_post(&sem_worker_libre);
    if (logger) {
        log_info(logger, "## Se conecta el Worker %s - Cantidad total de Workers: %d", w->id , cantidad_workers());
    }
    
}


void quitar_worker_por_sock(int sock) {
    pthread_mutex_lock(&mutex_workers);
    if (g_workers) {
        for (int i = 0; i < list_size(g_workers); i++) {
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

void registrar_qc_query(int qc_sock, char* path, int prioridad, t_log* logger) {
    t_qc_query* q = malloc(sizeof *q);
    q->qc_sock   = qc_sock;
    q->path      = strdup(path);
    q->prioridad = prioridad;
    q->pc        = 0;

    pthread_mutex_lock(&mutex_qc_inbox);
    if (!g_qc_by_sock) g_qc_by_sock = dictionary_create();

    // id autoincremental (iniciado en 0, declarado static/global)
    q->query_id  = next_query_id++;

    // key del diccionario (NO liberarla luego)
    char keybuf[32];
    snprintf(keybuf, sizeof(keybuf), "%d", qc_sock);
    char* key = strdup(keybuf);          // queda propiedad del diccionario

    dictionary_put(g_qc_by_sock, key, q); // el diccionario conserva 'key' tal cual
    pthread_mutex_unlock(&mutex_qc_inbox);

    int nmulti = cantidad_workers();
    log_info(logger,
        "## Se conecta un Query Control para ejecutar la Query %s con prioridad %d - Id asignado: %d. Nivel multiprogramación %d",
        q->path, q->prioridad, q->query_id, nmulti);

    pthread_mutex_lock(&mutex_ready);
    list_add(g_ready, q); 
    pthread_mutex_unlock(&mutex_ready);
    sem_post(&sem_query_ready);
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

void enviar_ejecutar_query(int sock, int qid,  char* path, int pc) {
    t_paquete *p = malloc(sizeof(t_paquete));
    p->codigo_operacion = EJECUTAR_QUERY;
    p->buffer = malloc(sizeof(t_buffer));

    int len_path = (int)strlen(path) + 1; // incluye '\0'

    // Ítems: QID(int), PATH(str), PC(int)
    int sz = 0;
    sz += sizeof(int) + sizeof(int); // QID
    sz += sizeof(int) + len_path;    // PATH
    sz += sizeof(int) + sizeof(int); // PC

    p->buffer->size = sz;
    p->buffer->stream = malloc(sz);

    int desp = 0;
    int item_int = sizeof(int);

    // QID
    memcpy(p->buffer->stream + desp, &item_int, sizeof(int)); desp += sizeof(int);
    memcpy(p->buffer->stream + desp, &qid, item_int);         desp += item_int;

    // PATH
    memcpy(p->buffer->stream + desp, &len_path, sizeof(int)); desp += sizeof(int);
    memcpy(p->buffer->stream + desp, path, len_path);         desp += len_path;

    // PC
    memcpy(p->buffer->stream + desp, &item_int, sizeof(int)); desp += sizeof(int);
    memcpy(p->buffer->stream + desp, &pc, item_int);          desp += item_int;

    int total = p->buffer->size + 2*sizeof(int);
    void *ser = serializar_paquete(p, total);
    send(sock, ser, total, 0);


    free(ser);
    eliminar_paquete(p);
}

/* ========= BUSQUEDA DE QUERYS ========= */ 

t_qc_query* buscar_qc_por_sock(int qc_sock) {
    if (!g_qc_by_sock) return NULL;
    // OJO: dictionary_keys devuelve referencias a las keys; no las liberes
    t_list* keys = dictionary_keys(g_qc_by_sock);
    t_qc_query* res = NULL;
    for (int i = 0; i < list_size(keys); ++i) {
        char* k = list_get(keys, i);
        t_qc_query* q = dictionary_get(g_qc_by_sock, k);
        if (q && q->qc_sock == qc_sock) { res = q; break; }
    }
    list_destroy(keys);
    return res;
}

t_qc_query* buscar_qc_por_id(int query_id) { //Lista global de queries
    if (!g_qc_by_sock) return NULL;
    t_list* keys = dictionary_keys(g_qc_by_sock);
    t_qc_query* res = NULL;
    for (int i = 0; i < list_size(keys); ++i) {
        char* k = list_get(keys, i);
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

    if (!g_workers || list_size(g_workers) == 0 ||
        !g_ready || list_is_empty(g_ready)) {
        pthread_mutex_unlock(&mutex_qc_inbox);
        pthread_mutex_unlock(&mutex_workers);
        return;
    }

    for (int i = 0; i < list_size(g_workers) && !list_is_empty(g_ready); i++) {
        t_worker* w = list_get(g_workers, i);
        if (!w) continue;

        if (w->current_qid == -1 && !list_is_empty(g_ready)) {
            t_qc_query* q = list_get(g_ready,0);
            if (!q) break;

            // Enviar a ejecutar: [QID][PATH][PC]
            enviar_ejecutar_query(w->sock, q->query_id, q->path, q->pc);            

            // Marcar worker ocupado con esa query
            w->current_qid = q->query_id;

            // Mantener índice de ejecución por worker (opcional pero útil)
            if (!g_exec_by_worker) g_exec_by_worker = dictionary_create();
            char keybuf[32];
            snprintf(keybuf, sizeof keybuf, "%d", w->sock);
            dictionary_put(g_exec_by_worker, strdup(keybuf), q);  // NO se libera

            log_info(logger, "## Se envia la Query %d al Worker %s", q->query_id, w->id);
        }
    }

    pthread_mutex_unlock(&mutex_qc_inbox);
    pthread_mutex_unlock(&mutex_workers);
}

// BUSCA UN WORKER LIBRE Y CHEQUEA DE LA COLA DE READY (SOLO FIFO POR AHORA)

