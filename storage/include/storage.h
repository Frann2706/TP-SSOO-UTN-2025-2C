#ifndef STORAGE_H
#define STORAGE_H

#include <commons/log.h>
#include <commons/config.h>
#include <socket_utils.h>
#include <structs.h>

int mkdir_si_no_existe(char* dir);

int setear_o_usar_fs(void);

int reservar_bloque_fisico(t_storage_fs* fs);

void liberar_bloque_fisico(t_storage_fs* fs, int bloque);

int crear_logical_block(t_storage_fs* fs, char* logical_path, int bloque_fisico);

int eliminar_logical_block(char* logical_path);

int actualizar_metadata_config(char* path_metadata, int nuevo_tamanio, char* blocks_str);

char* recibir_string_desde_lista(t_list* valores, int idx);

int recibir_int_desde_lista(t_list* valores, int idx);  

char* path_metadata(char* file, char* tag);

void crear_directorio_file_tag(char* file, char* tag);

void asignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, uint32_t block_size, t_bitarray* bitmap, uint32_t total_blocks);

void desasignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, t_bitarray* bitmap, uint32_t block_size);

void copiar_bloques_file_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, uint32_t block_size);

void read_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_lectura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size);

void write_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size);

void liberar_bloques_file_tag(t_file_tag_metadata* meta, t_bitarray* bitmap);

t_file_tag_metadata* t_file_tag_metadata_create(const char* nombre_archivo, const char* nombre_tag);

void t_file_tag_metadata_save(const char* path, t_file_tag_metadata* meta);

void t_file_tag_metadata_destroy(t_file_tag_metadata* meta);

t_file_tag_metadata* t_file_tag_metadata_load(const char* path, t_file_tag_metadata* meta);


#endif