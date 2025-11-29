#ifndef STRUCTS_H
#define STRUCTS_H

#include <commons/config.h>
#include <commons/log.h>
#include <commons/bitarray.h>
#include <stdbool.h>
#include <stdint.h>
#include <pthread.h>

#define MAX_BLOCK_PATH 256
#define MAX_FILE_NAME 128
#define MAX_TAG_NAME 64

// Estados de un File:Tag
typedef enum {
    WORK_IN_PROGRESS,
    COMMITED
} t_file_tag_state;

// Estructura principal del FileSystem
typedef struct {
    uint32_t fs_size;               // Tamaño total del FS (bytes)
    uint32_t block_size;            // Tamaño de cada bloque físico (bytes)
    uint32_t block_count;           // Cantidad total de bloques físicos
    t_bitarray* bitmap;             // Bitarray de bloques físicos
    char bitmap_path[MAX_BLOCK_PATH];
    char superblock_path[MAX_BLOCK_PATH];
    char hash_index_path[MAX_BLOCK_PATH];
    char physical_blocks_dir[MAX_BLOCK_PATH];
    char files_dir[MAX_BLOCK_PATH];
} t_storage_fs;

// Metadata de un File:Tag
typedef struct {
    char file_name[MAX_FILE_NAME];
    char tag_name[MAX_TAG_NAME];
    uint32_t size;                  // Tamaño del File:Tag (bytes)
    t_file_tag_state state;         // Estado (WORK_IN_PROGRESS/COMMITED)
    int* block_numbers;             // Array con índices de bloques físicos
    uint32_t block_count;           // Cantidad de bloques asignados
} t_file_tag_metadata;

typedef struct {
    int socket;
    char* id;
} t_worker_storage;


t_file_tag_metadata* t_file_tag_metadata_create( char* nombre_archivo,  char* nombre_tag);

void t_file_tag_metadata_save( char* path, t_file_tag_metadata* m);

void t_file_tag_metadata_destroy(t_file_tag_metadata* m);

void t_file_tag_metadata_load(char* path, t_file_tag_metadata* m);

void registrar_worker_storage(int sock, const char* ident, t_log* logger);
void quitar_worker_por_socket(int sock, t_log* logger);
int cantidad_workers_storage(void);


#endif