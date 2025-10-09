#include <commons/log.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <string.h>
#include <op_code.h>
#include <commons/collections/list.h>
#include <protocolo.h>
#include <commons/config.h>
#include <structs.h>
#include <storage.h>

extern char* punto_montaje;
extern t_log* logger;
extern bool fresh_start;
extern int block_size;
extern int fs_size;
extern bool fresh_start;
extern int retardo_operacion;
extern int retardo_aceso_bloque; 
extern t_bitarray* bitmap;

// Variables globales seteadas aca
extern int cant_bloques;
extern t_storage_fs* fs;

extern pthread_mutex_t mutex_bitmap;
extern pthread_mutex_t mutex_hash_index;
extern pthread_mutex_t mutex_metadata; 


// CREATE
void handle_create(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);

    // recibir paquete como t_list*
    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_create: recibir_paquete devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // validar cantidad de items esperada: file, tag, query_id
    if (list_size(valores) != 3) {
        log_error(logger, "handle_create: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // extraer items 
    char* nombre_archivo = (char*) list_get(valores, 0); // string con '\0'
    char* nombre_tag     = (char*) list_get(valores, 1); // string con '\0'
    int*  query_id_ptr   = (int*)  list_get(valores, 2); // puntero a int 

    int query_id = *query_id_ptr;

    log_info(logger, "CREATE %s:%s (query_id=%d)", nombre_archivo, nombre_tag, query_id);

    // logica

    crear_directorio_file_tag(nombre_archivo, nombre_tag);

    char* path = path_metadata(nombre_archivo, nombre_tag);
    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    t_file_tag_metadata_save(path, meta);

    t_file_tag_metadata_destroy(meta);
    free(path);

    // mandamos la confirmacion y liberamos la lista 
    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);

    list_destroy_and_destroy_elements(valores, free);

    pthread_mutex_unlock(&mutex_metadata);
}

// TRUNCATE
void handle_truncate(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);
    pthread_mutex_lock(&mutex_bitmap);

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_truncate: recibir_paquete devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_bitmap);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    if (list_size(valores) != 4) {
        log_error(logger, "handle_truncate: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_bitmap);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // extraer elementos
    char* nombre_archivo   = (char*) list_get(valores, 0); // string con '\0'
    char* nombre_tag       = (char*) list_get(valores, 1); // string con '\0'
    int*  nuevo_tamanio_p  = (int*)  list_get(valores, 2); // puntero a int
    int*  query_id_p       = (int*)  list_get(valores, 3); // puntero a int

    int nuevo_tamanio = *nuevo_tamanio_p;
    int query_id = *query_id_p;

    log_info(logger, "TRUNCATE %s:%s %d (query_id=%d)", nombre_archivo, nombre_tag, nuevo_tamanio, query_id);

    // logica
    char* path = path_metadata(nombre_archivo, nombre_tag);

    t_file_tag_metadata* meta = malloc(sizeof(t_file_tag_metadata));
    if (!meta) {
        log_error(logger, "handle_truncate: malloc meta falló");
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_bitmap);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // carga la metadata existente 
    t_file_tag_metadata_load(path, meta);

    if (nuevo_tamanio > meta->size){
        asignar_bloques_logicos(meta, nuevo_tamanio, block_size, fs->bitmap, cant_bloques);
    } else {
        desasignar_bloques_logicos(meta, nuevo_tamanio, fs->bitmap, block_size);
    }
        
    // actualizar tamaño
    meta->size = nuevo_tamanio;

    t_file_tag_metadata_save(path, meta);
    t_file_tag_metadata_destroy(meta);
    free(meta);
    free(path);

    // mandamos la confirmacion y liberamos la lista 
    int resultado_ok = LISTO_OK;
    if (send(socket_cliente, &resultado_ok, sizeof(int), 0) <= 0) {
        log_error(logger, "handle_truncate: fallo al enviar respuesta");
    }

    list_destroy_and_destroy_elements(valores, free);

    pthread_mutex_unlock(&mutex_bitmap);
    pthread_mutex_unlock(&mutex_metadata);
}


// TAG (Clonar File:Tag)
void handle_tag(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_tag: recibir_paquete devolvió NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // esperamos 5 items: src_file, src_tag, dst_file, dst_tag, query_id
    if (list_size(valores) != 5) {
        log_error(logger, "handle_tag: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // extraer los elementos 
    char* src_file = (char*) list_get(valores, 0); // string con '\0'
    char* src_tag  = (char*) list_get(valores, 1); // string con '\0'
    char* dst_file = (char*) list_get(valores, 2); // string con '\0'
    char* dst_tag  = (char*) list_get(valores, 3); // string con '\0'
    int*  query_id_p = (int*) list_get(valores, 4); // puntero a int

    int query_id = *query_id_p; // si lo necesitás para logs

    log_info(logger, "TAG %s:%s -> %s:%s (query_id=%d)", src_file, src_tag, dst_file, dst_tag, query_id);

    // logica

    // Cargar metadata origen
    char* path_src = path_metadata(src_file, src_tag);
    t_file_tag_metadata* meta_src = malloc(sizeof(t_file_tag_metadata));
    if (!meta_src) {
        log_error(logger, "handle_tag: malloc meta_src falló");
        free(path_src);
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }
    t_file_tag_metadata_load(path_src, meta_src);

    // Crear directorio y metadata destino (clon)
    crear_directorio_file_tag(dst_file, dst_tag);
    char* path_dst = path_metadata(dst_file, dst_tag);
    t_file_tag_metadata* meta_dst = t_file_tag_metadata_create(dst_file, dst_tag);
    if (!meta_dst) {
        log_error(logger, "handle_tag: t_file_tag_metadata_create falló");
        t_file_tag_metadata_destroy(meta_src);
        free(meta_src);
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // Clonamos campos relevantes
    meta_dst->size = meta_src->size;
    meta_dst->state = WORK_IN_PROGRESS;
    meta_dst->block_count = meta_src->block_count;

    if (meta_src->block_count > 0 && meta_src->block_numbers) {
        meta_dst->block_numbers = malloc(sizeof(int) * meta_src->block_count);
        if (meta_dst->block_numbers) {
            memcpy(meta_dst->block_numbers, meta_src->block_numbers, sizeof(int) * meta_src->block_count);
        } else {
            // si falla malloc, dejamos block_numbers NULL y loggeamos
            log_error(logger, "handle_tag: fallo malloc para block_numbers en destino");
            meta_dst->block_count = 0;
        }
    } else {
        meta_dst->block_numbers = NULL;
    }

    t_file_tag_metadata_save(path_dst, meta_dst);

    copiar_bloques_file_tag(src_file, src_tag, dst_file, dst_tag, meta_src, meta_dst, block_size);

    // Liberar metadata y paths
    t_file_tag_metadata_destroy(meta_src);
    t_file_tag_metadata_destroy(meta_dst);
    free(meta_src);
    free(meta_dst);
    free(path_src);
    free(path_dst);

    int resultado_ok = LISTO_OK;
    if (send(socket_cliente, &resultado_ok, sizeof(int), 0) <= 0) {
        log_error(logger, "handle_tag: fallo al enviar respuesta");
    }

    list_destroy_and_destroy_elements(valores, free);

    pthread_mutex_unlock(&mutex_metadata);
}

// COMMIT
void handle_commit(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);
    pthread_mutex_lock(&mutex_hash_index);

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_commit: recibir_paquete devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_hash_index);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // esperamos 3 items: file, tag, query_id
    if (list_size(valores) != 3) {
        log_error(logger, "handle_commit: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_hash_index);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    // extraer elementos
    char* nombre_archivo = (char*) list_get(valores, 0); // string con '\0'
    char* nombre_tag     = (char*) list_get(valores, 1); // string con '\0'
    int*  query_id_p     = (int*)  list_get(valores, 2); // puntero a int

    int query_id = *query_id_p; // si lo necesitás para logs
    log_info(logger, "COMMIT %s:%s (query_id=%d)", nombre_archivo, nombre_tag, query_id);

    // logica
    char* path = path_metadata(nombre_archivo, nombre_tag);
    t_file_tag_metadata* meta = malloc(sizeof(t_file_tag_metadata));
    if (!meta) {
        log_error(logger, "handle_commit: malloc para meta fallo");
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_hash_index);
        pthread_mutex_unlock(&mutex_metadata);
        return;
    }

    t_file_tag_metadata_load(path, meta);

    meta->state = COMMITED;
    t_file_tag_metadata_save(path, meta);

    t_file_tag_metadata_destroy(meta);
    free(path);

    // Responder OK al cliente
    int resultado_ok = LISTO_OK;
    if (send(socket_cliente, &resultado_ok, sizeof(int), 0) <= 0) {
        log_error(logger, "handle_commit: fallo al enviar respuesta");
    }

    list_destroy_and_destroy_elements(valores, free);
    pthread_mutex_unlock(&mutex_hash_index);
    pthread_mutex_unlock(&mutex_metadata);
}

// READ Y BLOCK FALTAN Q LLEGUEN LOS PARAMETROS DE PARTE DEL WORKER(LUCHARDO)


// READ_BLOCK
void handle_read_block(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);
    pthread_mutex_lock(&mutex_bitmap);

    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_lectura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_lectura, sizeof(int), 0);

    log_info(logger, "READ_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_lectura);

    usleep(retardo_aceso_bloque * 1000);

    // Leer del bloque correspondiente 
    char* buffer_leido = calloc(1, tamanio_lectura);
    int resultado_lectura = read_block_file_tag(
        file, tag, base_direccion, tamanio_lectura, buffer_leido, NULL, block_size
    );

    if (resultado_lectura == 0) {
        int num_bloque = base_direccion / block_size;
        log_info(logger, "## - Bloque Lógico Leído %s:%s - Número de Bloque: %d", file, tag, num_bloque);
        send(socket_cliente, buffer_leido, tamanio_lectura, 0);
    } else {
        log_error(logger, "READ_BLOCK: Error leyendo bloque %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_lectura);
        int err = -1;
        send(socket_cliente, &err, sizeof(int), 0);
    }
    free(buffer_leido);

    pthread_mutex_unlock(&mutex_bitmap);
    pthread_mutex_unlock(&mutex_metadata);
}

// WRITE_BLOCK
void handle_write_block(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);
    pthread_mutex_lock(&mutex_bitmap);

    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_escritura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_escritura, sizeof(int), 0);
    char* buffer = malloc(tamanio_escritura);
    recv(socket_cliente, buffer, tamanio_escritura, 0);

    log_info(logger, "WRITE_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_escritura);

    usleep(retardo_aceso_bloque * 1000);

    int resultado_escritura = write_block_file_tag(
        file, tag, base_direccion, tamanio_escritura, buffer, NULL, block_size
    );

    if (resultado_escritura == 0) {
        int num_bloque = base_direccion / block_size;
        log_info(logger, "## - Bloque Lógico Escrito %s:%s - Número de Bloque: %d", file, tag, num_bloque);
        int resultado_ok = 1;
        send(socket_cliente, &resultado_ok, sizeof(int), 0);
    } else {
        log_error(logger, "WRITE_BLOCK: Error escribiendo bloque %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_escritura);
        int err = -1;
        send(socket_cliente, &err, sizeof(int), 0);
    }

    free(buffer);

    pthread_mutex_unlock(&mutex_bitmap);
    pthread_mutex_unlock(&mutex_metadata);
}

// DELETE
void handle_delete(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    pthread_mutex_lock(&mutex_metadata);
    pthread_mutex_lock(&mutex_bitmap);

    t_list* args = recibir_paquete(socket_cliente);

    char* file = list_get(args, 0);
    char* tag  = list_get(args, 1);
    int* query_id = list_get(args, 2); 
    
    log_info(logger, "DELETE %s:%s", file, tag);

    char* dir_tag = string_from_format("%s/fs/files/%s/%s", punto_montaje, file, tag);
    char* path = string_from_format("%s/metadata.cfg", dir_tag);

    remove(path);
    rmdir(dir_tag);

    free(dir_tag);
    free(path);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);

    // Libero memoria de la lista y sus elementos
    list_destroy_and_destroy_elements(args, free);

    pthread_mutex_unlock(&mutex_bitmap);
    pthread_mutex_unlock(&mutex_metadata);
}


// HANDSHAKE_STORAGE
void handle_handshake_storage(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);

    log_info(logger, "Recibí HANDSHAKE_STORAGE de un Worker");
    char* id = recibir_nombre(socket_cliente, logger);
    
    log_info(logger, "se conectó el worker con id %s", id);
    // Crear basura DE LISTA O ALGO DE WOREKRs

    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = HANDSHAKE_WORKER;
    crear_buffer(paquete); 

    cargar_int_buffer(paquete->buffer, block_size);

    enviar_paquete(paquete, socket_cliente);

    eliminar_paquete(paquete);
}