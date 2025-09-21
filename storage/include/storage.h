#ifndef STORAGE_H
#define STORAGE_H

#include <commons/log.h>
#include <commons/config.h>
#include <socket_utils.h>
#include "structs.h"

int mkdir_si_no_existe(const char* dir);

bool montar_o_formatear_fs(void);

int setear_o_usar_fs(t_log* logger, char* punto_montaje, bool fresh_start, int fs_size, int block_size);

int reservar_bloque_fisico(t_storage_fs* fs);

void liberar_bloque_fisico(t_storage_fs* fs, int bloque);

int crear_logical_block(t_storage_fs* fs, const char* logical_path, int bloque_fisico);

int eliminar_logical_block(const char* logical_path);

int actualizar_metadata_config(const char* path_metadata, int nuevo_tamanio, const char* blocks_str);

char* recibir_string_desde_lista(t_list* valores, int idx);

int recibir_int_desde_lista(t_list* valores, int idx);  

char* path_metadata(const char* file, const char* tag);

void crear_directorio_file_tag(const char* file, const char* tag);

void asignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, uint32_t block_size, t_bitarray* bitmap, uint32_t total_blocks);

void desasignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, t_bitarray* bitmap, uint32_t block_size);

void copiar_bloques_file_tag(const char* src_file, const char* src_tag, const char* dst_file, const char* dst_tag, t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, uint32_t block_size);

void read_block_file_tag(const char* file, const char* tag, int base_direccion, int tamanio_lectura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size);

void write_block_file_tag(const char* file, const char* tag, int base_direccion, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size);


#endif