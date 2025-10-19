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

char* path_metadata(char* file, char* tag);

void crear_directorio_file_tag(char* file, char* tag);

void asignar_bloques_logicos(t_file_tag_metadata* meta, int nuevo_tamanio, int block_size, t_bitarray* bitmap, int total_blocks);

void desasignar_bloques_logicos(t_file_tag_metadata* meta, int nuevo_tamanio, t_bitarray* bitmap, int block_size);

void copiar_bloques_file_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, int block_size);

void read_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_lectura, char* buffer, t_file_tag_metadata* meta, int block_size);

void write_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, int block_size);

void liberar_bloques_file_tag(t_file_tag_metadata* meta, t_bitarray* bitmap);

void agrandar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger);

void achicar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger);

long obtener_link_count(const char* path);

char* calcular_hash_bloque(int nro_bloque_fisico, t_log* logger);
int buscar_nro_bloque_por_hash(const char* hash, t_log* logger);
void agregar_hash_a_indice(const char* hash, int nro_bloque_fisico, t_log* logger);

int bitmap_marcar_libre(const char* punto_montaje, int nro_bloque, t_log* logger);

int blocks_hash_index_remove_entry_for_block(const char* punto_montaje, int nro_bloque, t_log* logger);


#endif