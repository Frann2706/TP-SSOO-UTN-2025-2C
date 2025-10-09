#include "structs.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <errno.h>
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
// Si falla, loguea y sale (void).
void t_file_tag_metadata_save(char* path, t_file_tag_metadata* m) {
    pthread_mutex_lock(&mutex_metadata);

    const char* estado_str = (m->state == WORK_IN_PROGRESS) ? "WORK_IN_PROGRESS" : "COMMITED";

    // Construir BLOCKS=[...]
    size_t cap = 2 + (size_t)m->block_count * 12; // [,] + números+comas
    char* blocks_str = malloc(cap >= 3 ? cap : 3); // "[]\0" son 3 bytes
    if (!blocks_str) {
        log_error(logger, "[storage/save] sin memoria para blocks_str");
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    if (m->block_count == 0) {
        strcpy(blocks_str, "[]");
    } else {
        char* p = blocks_str; *p++ = '[';
        for (uint32_t i = 0; i < m->block_count; i++) {
            int n = snprintf(p, cap - (size_t)(p - blocks_str), (i + 1 < m->block_count) ? "%d," : "%d", m->block_numbers[i]);
            if (n < 0 || (size_t)n >= cap - (size_t)(p - blocks_str)) {
                log_error(logger, "[storage/save] overflow formateando BLOCKS");
                free(blocks_str);
                pthread_mutex_unlock(&mutex_metadata);
                return;
            }
            p += n;
        }
        *p++ = ']'; *p = '\0';
    }

    // Texto final (OJO Ñ en UTF-8)
    size_t need = 64 + strlen(blocks_str);
    char* texto = malloc(need);
    if (!texto) {
        log_error(logger, "[storage/save] sin memoria para buffer de salida");
        free(blocks_str);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    int n = snprintf(texto, need, "TAMAÑO=%u\nESTADO=%s\nBLOCKS=%s\n", m->size, estado_str, blocks_str);
    if (n < 0 || (size_t)n >= need) {
        log_error(logger, "[storage/save] overflow escribiendo metadata");
        free(texto); free(blocks_str);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    free(blocks_str);

    // path.tmp
    size_t plen = strlen(path);
    char* tmp_path = malloc(plen + 5);
    if (!tmp_path) {
        log_error(logger, "[storage/save] sin memoria para tmp_path");
        free(texto);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    strcpy(tmp_path, path); strcat(tmp_path, ".tmp");

    FILE* f = fopen(tmp_path, "w");
    if (!f) {
        log_error(logger, "[storage/save] no pude abrir %s: %s", tmp_path, strerror(errno));
        free(tmp_path); free(texto);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    size_t want = strlen(texto);
    size_t writ = fwrite(texto, 1, want, f);
    if (writ != want) {
        log_error(logger, "[storage/save] write corto en %s (%zu/%zu): %s", tmp_path, writ, want, strerror(errno));
        fclose(f); unlink(tmp_path); free(tmp_path); free(texto);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    fflush(f);
    fsync(fileno(f));
    fclose(f);

    if (rename(tmp_path, path) != 0) {
        log_error(logger, "[storage/save] rename(%s → %s) falló: %s", tmp_path, path, strerror(errno));
        unlink(tmp_path);
        free(tmp_path); free(texto);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    free(tmp_path);
    free(texto);
    pthread_mutex_unlock(&mutex_metadata);
}


// Carga la metadata desde un archivo (asumiendo formato igual al de save)
void t_file_tag_metadata_load(char* path, t_file_tag_metadata* m) {
    pthread_mutex_lock(&mutex_metadata);

    t_config* cfg = config_create(path);
    if (!cfg) {
        log_error(logger, "[storage/load] no pude abrir %s: %s", path, strerror(errno));
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    if (!config_has_property(cfg, "TAMAÑO") ||
        !config_has_property(cfg, "ESTADO") ||
        !config_has_property(cfg, "BLOCKS")) {
        log_error(logger, "[storage/load] faltan claves en %s (TAMAÑO/ESTADO/BLOCKS)", path);
        config_destroy(cfg);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    m->size = (uint32_t) config_get_int_value(cfg, "TAMAÑO");

    const char* estado_str = config_get_string_value(cfg, "ESTADO");
    m->state = (estado_str && strcmp(estado_str, "WORK_IN_PROGRESS") == 0) ? WORK_IN_PROGRESS : COMMITED;

    // limpiar lista previa
    free(m->block_numbers);
    m->block_numbers = NULL;
    m->block_count   = 0;

    // BLOCKS
    char** arr = config_get_array_value(cfg, "BLOCKS"); // ["17","2","5",NULL] o NULL/[]
    if (arr) {
        size_t c = 0; while (arr[c]) c++;
        if (c > 0) {
            m->block_numbers = malloc(sizeof(int) * c);
            if (!m->block_numbers) {
                log_error(logger, "[storage/load] sin memoria para block_numbers (c=%zu)", c);
                for (size_t i = 0; i < c; i++) free(arr[i]);
                free(arr);
                config_destroy(cfg);
                pthread_mutex_unlock(&mutex_metadata);
                return;
            }
            for (size_t i = 0; i < c; i++) {
                m->block_numbers[i] = atoi(arr[i]);
                free(arr[i]);
            }
            m->block_count = (uint32_t)c;
            free(arr);
        } else {
            free(arr); // lista vacía []
        }
    }

    config_destroy(cfg);
    pthread_mutex_unlock(&mutex_metadata);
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

