#ifndef STRUCTS_H
#define STRUCTS_H

#pragma once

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

// Configuración principal del módulo Storage
typedef struct {
    char* punto_montaje;            // Path raíz del FS
    uint32_t puerto_escucha;        // Puerto para conexión de Workers
    bool fresh_start;               // Indica si inicializa desde cero
    uint32_t retardo_operacion;     // ms para cada operación
    uint32_t retardo_acceso_bloque; // ms por acceso a bloque
    t_log* logger;                  // Logger de commons
    char* log_level;                // Nivel de log
} t_storage_config;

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
    pthread_mutex_t mutex_bitmap;
    pthread_mutex_t mutex_metadata;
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


#endif