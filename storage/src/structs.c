#include "structs.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <variables_globales.h>

// Crea una metadata vacía para un File:Tag
t_file_tag_metadata* t_file_tag_metadata_create(char* file_name, char* tag_name) {
    t_file_tag_metadata* m = malloc(sizeof(t_file_tag_metadata));
    strncpy(m->file_name, file_name, MAX_FILE_NAME);
    strncpy(m->tag_name, tag_name, MAX_TAG_NAME);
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
int t_file_tag_metadata_save(char* path, t_file_tag_metadata* m) {
    pthread_mutex_lock(&(fs->mutex_metadata));
    FILE* f = fopen(path, "w");
    if (!f) {
        pthread_mutex_unlock(&(fs->mutex_metadata));
        return -1;
    } 
    fprintf(f, "TAMANO=%u\n", m->size);
    fprintf(f, "ESTADO=%s\n", m->state == WORK_IN_PROGRESS ? "WORK_IN_PROGRESS" : "COMMITED");
    fprintf(f, "BLOQUES=%u\n", m->block_count);
    if (m->block_count > 0 && m->block_numbers) {
        fprintf(f, "LISTA_BLOQUES=");
        for (uint32_t i = 0; i < m->block_count; i++) {
            fprintf(f, "%d", m->block_numbers[i]);
            if (i < m->block_count - 1) fprintf(f, ",");
        }
        fprintf(f, "\n");
    }
    fclose(f);
    pthread_mutex_unlock(&(fs->mutex_metadata));
    return 0;
}

// Carga la metadata desde un archivo (asumiendo formato igual al de save)
int t_file_tag_metadata_load(char* path, t_file_tag_metadata* m) {
    FILE* f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "TAMANO=", 7) == 0) {
            m->size = (uint32_t) atoi(line+7);
        } else if (strncmp(line, "ESTADO=WORK_IN_PROGRESS", 23) == 0) {
            m->state = WORK_IN_PROGRESS;
        } else if (strncmp(line, "ESTADO=COMMITED", 15) == 0) {
            m->state = COMMITED;
        } else if (strncmp(line, "BLOQUES=", 8) == 0) {
            m->block_count = (uint32_t) atoi(line+8);
            if (m->block_count > 0) {
                m->block_numbers = malloc(sizeof(int) * m->block_count);
                memset(m->block_numbers, 0, sizeof(int) * m->block_count);
            }
        } else if (strncmp(line, "LISTA_BLOQUES=", 14) == 0) {
            char* ptr = line+14;
            for (uint32_t i = 0; i < m->block_count; i++) {
                m->block_numbers[i] = atoi(ptr);
                ptr = strchr(ptr, ',');
                if (!ptr) break;
                ptr++;
            }
        }
    }
    fclose(f);
    return 0;
}