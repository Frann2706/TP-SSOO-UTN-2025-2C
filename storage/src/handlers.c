#include <commons/log.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <string.h>
#include <op_code.h>
#include <commons/collections/list.h>
#include <protocolo.h>
#include <commons/config.h>
#include "structs.h"

extern bool fresh_start;
extern int retardo_operacion;
extern int retardo_aceso_bloque;
extern char* punto_montaje;

extern int fs_size;
extern int block_size;

// CREATE
void handle_create(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);

    log_info(logger, "CREATE %s:%s", file, tag);

    crear_directorio_file_tag(file, tag);

    char* path = path_metadata(file, tag);
    t_file_tag_metadata* meta = t_file_tag_metadata_create(file, tag);
    t_file_tag_metadata_save(path, meta);

    t_file_tag_metadata_destroy(meta);
    free(path);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// TRUNCATE
void handle_truncate(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int nuevo_tamanio = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &nuevo_tamanio, sizeof(int), 0);

    log_info(logger, "TRUNCATE %s:%s %d", file, tag, nuevo_tamanio);

    char* path = path_metadata(file, tag);
    t_file_tag_metadata* meta = malloc(sizeof(t_file_tag_metadata));
    t_file_tag_metadata_load(path, meta);

    meta->size = nuevo_tamanio;
    // TODO: asignar/desasignar bloques lógicos según nuevo tamaño

    t_file_tag_metadata_save(path, meta);
    t_file_tag_metadata_destroy(meta);
    free(path);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// TAG (Clonar File:Tag)
void handle_tag(int socket_cliente, t_log* logger) {
    char src_file[MAX_FILE_NAME] = {0}, src_tag[MAX_TAG_NAME] = {0};
    char dst_file[MAX_FILE_NAME] = {0}, dst_tag[MAX_TAG_NAME] = {0};
    recv(socket_cliente, src_file, sizeof(src_file), 0);
    recv(socket_cliente, src_tag, sizeof(src_tag), 0);
    recv(socket_cliente, dst_file, sizeof(dst_file), 0);
    recv(socket_cliente, dst_tag, sizeof(dst_tag), 0);

    log_info(logger, "TAG %s:%s -> %s:%s", src_file, src_tag, dst_file, dst_tag);

    // Cargar metadata origen
    char* path_src = path_metadata(src_file, src_tag);
    t_file_tag_metadata* meta_src = malloc(sizeof(t_file_tag_metadata));
    t_file_tag_metadata_load(path_src, meta_src);

    // Crear directorio y metadata destino (clon)
    crear_directorio_file_tag(dst_file, dst_tag);
    char* path_dst = path_metadata(dst_file, dst_tag);
    t_file_tag_metadata* meta_dst = t_file_tag_metadata_create(dst_file, dst_tag);
    meta_dst->size = meta_src->size;
    meta_dst->state = WORK_IN_PROGRESS;
    meta_dst->block_count = meta_src->block_count;
    if (meta_src->block_count > 0 && meta_src->block_numbers) {
        meta_dst->block_numbers = malloc(sizeof(int) * meta_src->block_count);
        memcpy(meta_dst->block_numbers, meta_src->block_numbers, sizeof(int) * meta_src->block_count);
    }
    t_file_tag_metadata_save(path_dst, meta_dst);

    // TODO: copiar también los bloques físicos si es necesario (según modelo de FS)

    t_file_tag_metadata_destroy(meta_src);
    t_file_tag_metadata_destroy(meta_dst);
    free(path_src);
    free(path_dst);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// COMMIT
void handle_commit(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);

    log_info(logger, "COMMIT %s:%s", file, tag);

    char* path = path_metadata(file, tag);
    t_file_tag_metadata* meta = malloc(sizeof(t_file_tag_metadata));
    t_file_tag_metadata_load(path, meta);

    meta->state = COMMITED;
    t_file_tag_metadata_save(path, meta);

    t_file_tag_metadata_destroy(meta);
    free(path);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// READ_BLOCK
void handle_read_block(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_lectura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_lectura, sizeof(int), 0);

    log_info(logger, "READ_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_lectura);

    // TODO: leer del bloque correspondiente
    char* buffer_leido = calloc(1, tamanio_lectura);
    // read_block_file_tag(file, tag, base_direccion, tamanio_lectura, buffer_leido);

    send(socket_cliente, buffer_leido, tamanio_lectura, 0);
    free(buffer_leido);
}

// WRITE_BLOCK
void handle_write_block(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_escritura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_escritura, sizeof(int), 0);
    char* buffer = malloc(tamanio_escritura);
    recv(socket_cliente, buffer, tamanio_escritura, 0);

    log_info(logger, "WRITE_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_escritura);

    // TODO: escribir en el bloque correspondiente
    // write_block_file_tag(file, tag, base_direccion, tamanio_escritura, buffer);

    free(buffer);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// DELETE
void handle_delete(int socket_cliente, t_log* logger) {
    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);

    log_info(logger, "DELETE %s:%s", file, tag);

    char* dir_tag = string_from_format("%s/fs/files/%s/%s", punto_montaje, file, tag);
    char* path = string_from_format("%s/metadata.cfg", dir_tag);

    remove(path);
    rmdir(dir_tag);

    free(dir_tag);
    free(path);

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// HANDSHAKE_STORAGE
void handle_handshake_storage(int socket_cliente, t_log* logger) {
    log_info(logger, "Recibí HANDSHAKE_STORAGE de un Worker");
    int block_size = 4096; // TODO: obtener de config real
    send(socket_cliente, &block_size, sizeof(int), 0);
}