#include <commons/log.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <string.h>
#include <commons/collections/list.h>
#include <commons/config.h>
#include <protocolo.h>
#include <op_code.h>
#include <threads_st.h>
#include <storage.h>
#include <structs.h>
#include "handlers.h"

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
    log_info(logger, "CREATE");

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "[CREATE] recibir_paquete devolvió NULL");
        int res = 0; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        return;
    }

    if (list_size(valores) != 3) {
        log_error(logger, "[CREATE] cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int res = 0; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        return;
    }

    char* nombre_archivo = (char*) list_get(valores, 0);
    char* nombre_tag     = (char*) list_get(valores, 1);
    int*  query_id_ptr   = (int*)  list_get(valores, 2);
    int   query_id       = *query_id_ptr;

    // 1) Crear directorios (no rompe si ya existen)
    crear_directorio_file_tag(nombre_archivo, nombre_tag);

    // 2) Path a metadata
    char* path = path_metadata(nombre_archivo, nombre_tag);
    if (!path) {
        log_error(logger, "## %d - CREATE: sin memoria para path metadata %s:%s", query_id, nombre_archivo, nombre_tag);
        int res = WTF_ERROR; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // 3) Si ya existe metadata → rechazamos (evita pisar)
    FILE* fchk = fopen(path, "r");
    if (fchk) {
        fclose(fchk);
        log_error(logger, "## %d - CREATE rechazado: ya existe %s", query_id, path);
        int res = 0; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // 4) Armar metadata inicial
    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    if (!meta) {
        log_error(logger, "## %d - CREATE: sin memoria para metadata %s:%s", query_id, nombre_archivo, nombre_tag);
        int res = 0; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // 5) Guardar metadata (TAMAÑO=0, ESTADO=WIP, BLOCKS=[])
    t_file_tag_metadata_save(path, meta);

    // 6) Verificación mínima: que exista y tenga claves (uso commons/config)
    t_config* cfg = config_create(path);
    if (!cfg || !config_has_property(cfg, "TAMAÑO")
            || !config_has_property(cfg, "ESTADO")
            || !config_has_property(cfg, "BLOCKS")) {
        log_error(logger, "## %d - CREATE: metadata inválida en %s", query_id, path);
        if (cfg) config_destroy(cfg);
        t_file_tag_metadata_destroy(meta);
        free(path);
        int res = 0; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }
    config_destroy(cfg);

    log_info(logger, "## %d - CREATE OK %s:%s (metadata=%s)", query_id, nombre_archivo, nombre_tag, path);

    t_file_tag_metadata_destroy(meta);
    free(path);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);

    list_destroy_and_destroy_elements(valores, free);
    log_info(logger, "termine el create");
}


// TRUNCATE
void handle_truncate(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "TRUNCATE");
    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_truncate: recibir_paquete devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        return;
    }

    if (list_size(valores) != 4) {
        log_error(logger, "handle_truncate: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        return;
    }

    char* nombre_archivo   = (char*) list_get(valores, 0);
    char* nombre_tag       = (char*) list_get(valores, 1);
    int*  nuevo_tamanio_p  = (int*)  list_get(valores, 2);
    int*  query_id_p       = (int*)  list_get(valores, 3);

    int nuevo_tamanio = *nuevo_tamanio_p;
    int query_id      = *query_id_p;

    if (nuevo_tamanio < 0) {
        log_error(logger, "TRUNCATE %s:%s tamaño negativo (%d) (query_id=%d)", nombre_archivo, nombre_tag, nuevo_tamanio, query_id);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    log_info(logger, "TRUNCATE %s:%s %d (query_id=%d)", nombre_archivo, nombre_tag, nuevo_tamanio, query_id);

    char* path = path_metadata(nombre_archivo, nombre_tag);
    if (!path) {
        log_error(logger, "handle_truncate: path_metadata devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Crear meta limpia (evita free de puntero basura dentro de load)
    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    if (!meta) {
        log_error(logger, "handle_truncate: sin memoria para metadata");
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        return;
    }

    // Cargar metadata existente
    t_file_tag_metadata_load(path, meta);

    // Si la consigna prohíbe truncar COMMITED, rechazá:
    if (meta->state == COMMITED) {
        log_error(logger, "TRUNCATE rechazado: %s:%s está COMMITED", nombre_archivo, nombre_tag);
        t_file_tag_metadata_destroy(meta);
        free(path);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Ajuste de bloques
    if (nuevo_tamanio > (int)meta->size) {
        // crecer
        asignar_bloques_logicos(meta, nuevo_tamanio, block_size, fs->bitmap, cant_bloques);

        // Validar que no haya quedado ningún bloque en -1 (sin espacio)
        for (uint32_t i = 0; i < meta->block_count; i++) {
            if (meta->block_numbers[i] < 0) {
                log_error(logger, "TRUNCATE sin espacio: bloque %u quedó en -1", i);
                // (opcional) revertir cambios aquí si querés consistencia estricta
                t_file_tag_metadata_destroy(meta);
                free(path);
                int resultado_err = 0;
                send(socket_cliente, &resultado_err, sizeof(int), 0);
                list_destroy_and_destroy_elements(valores, free);
                return;
            }
        }
    } else if (nuevo_tamanio < (int)meta->size) {
        // achicar
        desasignar_bloques_logicos(meta, nuevo_tamanio, fs->bitmap, block_size);
        // persistir bitmap
        msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
    } // igual tamaño: no hacer nada

    // actualizar tamaño y guardar
    meta->size = (uint32_t)nuevo_tamanio;
    t_file_tag_metadata_save(path, meta);

    t_file_tag_metadata_destroy(meta); // NO hagas free(meta); destroy ya libera
    free(path);

    int resultado_ok = LISTO_OK;
    if (send(socket_cliente, &resultado_ok, sizeof(int), 0) <= 0) {
        log_error(logger, "handle_truncate: fallo al enviar respuesta");
    }

    list_destroy_and_destroy_elements(valores, free);
}



// TAG (Clonar File:Tag)
void handle_tag(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "TAG");

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_tag: recibir_paquete devolvió NULL");

        // RESPONDER CON PAQUETE DE ERROR
        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR; // o el que uses
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        return;
    }

    // esperamos 5 items: src_file, src_tag, dst_file, dst_tag, query_id
    if (list_size(valores) != 5) {
        log_error(logger, "handle_tag: paquete con cantidad de items incorrecta (%d)", list_size(valores));

        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR;
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    char* src_file = (char*) list_get(valores, 0);
    char* src_tag  = (char*) list_get(valores, 1);
    char* dst_file = (char*) list_get(valores, 2);
    char* dst_tag  = (char*) list_get(valores, 3);
    int*  query_id_p = (int*) list_get(valores, 4);
    int   query_id = *query_id_p;

    log_info(logger, "TAG %s:%s -> %s:%s (query_id=%d)", src_file, src_tag, dst_file, dst_tag, query_id);

    // Paths
    char* path_src = path_metadata(src_file, src_tag);
    char* path_dst = path_metadata(dst_file, dst_tag);
    if (!path_src || !path_dst) {
        log_error(logger, "handle_tag: path_metadata devolvió NULL");

        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR;
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Si ya existe destino, rechazá (evita pisar)
    FILE* fchk = fopen(path_dst, "r");
    if (fchk) {
        fclose(fchk);
        log_error(logger, "handle_tag: destino ya existe (%s)", path_dst);

        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR;
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Cargar metadata origen (USAR FACTORY para evitar free de basura)
    t_file_tag_metadata* meta_src = t_file_tag_metadata_create(src_file, src_tag);
    if (!meta_src) {
        log_error(logger, "handle_tag: sin memoria para meta_src");

        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR;
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }
    t_file_tag_metadata_load(path_src, meta_src);

    // Crear directorio destino y metadata
    crear_directorio_file_tag(dst_file, dst_tag);
    t_file_tag_metadata* meta_dst = t_file_tag_metadata_create(dst_file, dst_tag);
    if (!meta_dst) {
        log_error(logger, "handle_tag: sin memoria para meta_dst");

        t_paquete* err = malloc(sizeof(t_paquete));
        err->codigo_operacion = WTF_ERROR;
        crear_buffer(err);
        enviar_paquete(err, socket_cliente);
        eliminar_paquete(err);

        t_file_tag_metadata_destroy(meta_src);
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Clonar campos (estado WIP)
    meta_dst->size        = meta_src->size;
    meta_dst->state       = WORK_IN_PROGRESS;
    meta_dst->block_count = meta_src->block_count;

    if (meta_src->block_count > 0 && meta_src->block_numbers) {
        meta_dst->block_numbers = malloc(sizeof(int) * meta_src->block_count);
        if (!meta_dst->block_numbers) {
            log_error(logger, "handle_tag: malloc block_numbers dst falló, dejo vacío");
            meta_dst->block_count   = 0;
            meta_dst->block_numbers = NULL;
        } else {
            memcpy(meta_dst->block_numbers, meta_src->block_numbers, sizeof(int) * meta_src->block_count);
        }
    }

    // Guardar metadata destino
    t_file_tag_metadata_save(path_dst, meta_dst);

    // (Tu versión copia bytes; ideal sería hardlinks, pero dejamos tu lógica)
    copiar_bloques_file_tag(src_file, src_tag, dst_file, dst_tag, meta_src, meta_dst, block_size);

    // Liberar
    t_file_tag_metadata_destroy(meta_src);
    t_file_tag_metadata_destroy(meta_dst);
    free(path_src);
    free(path_dst);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);

    list_destroy_and_destroy_elements(valores, free);
}

// COMMIT
void handle_commit(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "COMMIT");

    pthread_mutex_lock(&mutex_hash_index);

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_commit: recibir_paquete devolvio NULL");
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_hash_index);
        
        return;
    }

    // esperamos 3 items: file, tag, query_id
    if (list_size(valores) != 3) {
        log_error(logger, "handle_commit: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int resultado_err = 0;
        send(socket_cliente, &resultado_err, sizeof(int), 0);
        pthread_mutex_unlock(&mutex_hash_index);
        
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
    
}

// READ Y BLOCK FALTAN Q LLEGUEN LOS PARAMETROS DE PARTE DEL WORKER(LUCHARDO)

/*
// READ_BLOCK
void handle_read_block(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);


    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_lectura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_lectura, sizeof(int), 0);

    log_info(logger, "READ_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_lectura);

    //usleep(retardo_aceso_bloque * 1000);

    // Leer del bloque correspondiente 
    char* buffer_leido = calloc(1, tamanio_lectura);
    int resultado_lectura = read_block_file_tag(file, tag, base_direccion, tamanio_lectura, buffer_leido, NULL, block_size);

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

    
    
}

// WRITE_BLOCK
void handle_write_block(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);


    char file[MAX_FILE_NAME] = {0}, tag[MAX_TAG_NAME] = {0};
    int base_direccion = 0, tamanio_escritura = 0;
    recv(socket_cliente, file, sizeof(file), 0);
    recv(socket_cliente, tag, sizeof(tag), 0);
    recv(socket_cliente, &base_direccion, sizeof(int), 0);
    recv(socket_cliente, &tamanio_escritura, sizeof(int), 0);
    char* buffer = malloc(tamanio_escritura);
    recv(socket_cliente, buffer, tamanio_escritura, 0);

    log_info(logger, "WRITE_BLOCK %s:%s base=%d size=%d", file, tag, base_direccion, tamanio_escritura);

    //usleep(retardo_aceso_bloque * 1000);

    int resultado_escritura = write_block_file_tag(file, tag, base_direccion, tamanio_escritura, buffer, NULL, block_size);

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

    
    
}
*/

// DELETE
void handle_delete(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
        log_info(logger, "DELETE");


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

    
    
}


// HANDSHAKE_STORAGE
void handle_handshake_storage(int socket_cliente, t_log* logger) {
    //usleep(retardo_operacion * 1000);

    log_info(logger, "Recibí HANDSHAKE_STORAGE de un Worker");
    char* id = recibir_nombre(socket_cliente, logger);

    agregar_worker(id, socket_cliente);

    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = HANDSHAKE_WORKER;
    crear_buffer(paquete); 

    cargar_int_buffer(paquete->buffer, block_size);

    enviar_paquete(paquete, socket_cliente);

    eliminar_paquete(paquete);
}