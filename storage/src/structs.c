#include "structs.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <commons/collections/dictionary.h>

extern t_storage_fs* fs;
extern pthread_mutex_t mutex_bitmap;
extern pthread_mutex_t mutex_hash_index;
extern pthread_mutex_t mutex_metadata; 

extern t_log* logger;

extern t_dictionary* diccionario_workers;
extern pthread_mutex_t mutex_workers;
extern int total_workers;


// Crea una metadata vacía para un File:Tag
t_file_tag_metadata* t_file_tag_metadata_create(char* file_name, char* tag_name) {
    t_file_tag_metadata* m = malloc(sizeof(t_file_tag_metadata));
    memset(m, 0, sizeof(*m)); // default safe

    strncpy(m->file_name, file_name, MAX_FILE_NAME - 1);
    m->file_name[MAX_FILE_NAME - 1] = '\0';
    strncpy(m->tag_name, tag_name, MAX_TAG_NAME - 1);
    m->tag_name[MAX_TAG_NAME - 1] = '\0';

    m->size = 0;
    m->state = WORK_IN_PROGRESS;
    m->block_numbers = NULL;
    m->block_count = 0;
    return m;
}


// Libera la memoria de la metadata
void t_file_tag_metadata_destroy(t_file_tag_metadata* m) {
    if (m) {
        free(m->block_numbers); // Solo si fue reservado
        free(m);
    }
}

// Guarda la metadata en un archivo (sobrescribe)
void t_file_tag_metadata_save(char* path, t_file_tag_metadata* m) {
    pthread_mutex_lock(&mutex_metadata);

    FILE* f = fopen(path, "w");
    if (!f) {
        log_error(logger, "aaaaaaaaaaaaa");
        // logueá el error si tenés logger accesible
        // log_error(logger, "No pude abrir %s para escribir metadata", path);
        pthread_mutex_unlock(&mutex_metadata);
        return; // <<--- ¡salí antes de usar f!
    }

    fprintf(f, "TAMANO=%u\n", m->size);
    fprintf(f, "ESTADO=%s\n", m->state == WORK_IN_PROGRESS ? "WORK_IN_PROGRESS" : "COMMITED");
    fprintf(f, "BLOQUES=%u\n", m->block_count);

    if (m->block_count > 0 && m->block_numbers) {
        fprintf(f, "LISTA_BLOQUES=");
        for (uint32_t i = 0; i < m->block_count; i++) {
            fprintf(f, "%d", m->block_numbers[i]);
            if (i + 1 < m->block_count) fprintf(f, ",");
        }
        fprintf(f, "\n");
    }

    fclose(f);
    pthread_mutex_unlock(&mutex_metadata);
}


// Carga la metadata desde un archivo (asumiendo formato igual al de save)
t_file_tag_metadata* t_file_tag_metadata_load(char* path, t_file_tag_metadata* m) {
    FILE* f = fopen(path, "r");
    if (!f) {
        log_error(logger, "No pude abrir %s para leer metadata", path);
        return NULL;
    }

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "TAMANO=", 7) == 0) {
            m->size = (uint32_t) atoi(line + 7);
        } else if (strncmp(line, "ESTADO=WORK_IN_PROGRESS", 23) == 0) {
            m->state = WORK_IN_PROGRESS;
        } else if (strncmp(line, "ESTADO=COMMITED", 15) == 0) {
            m->state = COMMITED;
        } else if (strncmp(line, "BLOQUES=", 8) == 0) {
            m->block_count = (uint32_t) atoi(line + 8);
            if (m->block_count > 0) {
                m->block_numbers = malloc(sizeof(int) * m->block_count);
                memset(m->block_numbers, 0, sizeof(int) * m->block_count);
            }
        } else if (strncmp(line, "LISTA_BLOQUES=", 14) == 0) {
            char* ptr = line + 14;
            for (uint32_t i = 0; i < m->block_count && ptr; i++) {
                m->block_numbers[i] = atoi(ptr);
                ptr = strchr(ptr, ',');
                if (ptr) ptr++; // saltear coma
            }
        }
    }
    fclose(f);
    return m;
}


// Funciones de Diccionario global de workers
void agregar_worker(char* worker_id, int socket_fd) {
    if (!worker_id) return;

    // ⚠️ asegúrate de que el diccionario y el mutex están listos
    if (!diccionario_workers) {
        diccionario_workers = dictionary_create();   // crea si no existe
        // si preferís fallar en vez de crear:
        // log_error(logger, "diccionario_workers == NULL"); return;
    }

    t_worker* w = malloc(sizeof(t_worker));
    if (!w) return;
    w->id = strdup(worker_id);
    w->socket = socket_fd;

    char keybuf[32];
    snprintf(keybuf, sizeof(keybuf), "%d", socket_fd);
    char* key_socket = strdup(keybuf); 

    if (!key_socket) { free(w->id); free(w); return; }

    pthread_mutex_lock(&mutex_workers);

    // Si ya existía ese socket, reemplazamos limpiamente
    if (dictionary_has_key(diccionario_workers, key_socket)) {
        dictionary_remove_and_destroy(diccionario_workers, key_socket, free_worker);
        if (total_workers > 0) total_workers--;
    }

    // OJO: commons NO duplica la key; le pasamos ownership de key_socket
    dictionary_put(diccionario_workers, strdup(key_socket), w);
    total_workers++;

    pthread_mutex_unlock(&mutex_workers);

    log_info(logger, "[WORKER] Conectado id=%s fd=%d (total=%d)", worker_id, socket_fd, total_workers);
}

void quitar_worker_por_socket(int socket_fd) {
    char* key_socket = string_itoa(socket_fd);

    pthread_mutex_lock(&mutex_workers);

    t_worker* w = dictionary_get(diccionario_workers, key_socket);
    if (!w) {
        pthread_mutex_unlock(&mutex_workers);
        free(key_socket);
        log_warning(logger, "[WORKER] Desconexión de fd=%d, pero no estaba registrado", socket_fd);
        return;
    }

    int total_restante = (total_workers > 0) ? total_workers - 1 : 0;

    // Logueamos ANTES de liberar la estructura (para usar w->id)
    log_info(logger, "[WORKER] Desconectado id=%s fd=%d (total=%d)", w->id, socket_fd, total_restante);

    dictionary_remove_and_destroy(diccionario_workers, key_socket, free_worker);
    total_workers = total_restante;

    pthread_mutex_unlock(&mutex_workers);
    free(key_socket);
}

void free_worker(void* ptr) {
    if (!ptr) return;
    t_worker* worker = (t_worker*)ptr;
    free(worker->id);
    free(worker);
}

