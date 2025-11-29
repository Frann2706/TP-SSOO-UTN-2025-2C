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
#include <dirent.h>    
#include <errno.h>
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
extern pthread_mutex_t* mutexes_bloques_fisicos;


// CREATE
void handle_create(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "CREATE");

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "[CREATE] recibir_paquete devolvió NULL");
        int res = WTF_ERROR; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        return;
    }

    if (list_size(valores) != 3) {
        log_error(logger, "[CREATE] cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int res = WTF_ERROR; // LISTO_ERR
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
        log_error(logger, "%d - CREATE: sin memoria para path metadata %s:%s", query_id, nombre_archivo, nombre_tag);
        int res = WTF_ERROR; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // 3) Si ya existe metadata → rechazamos (evita pisar)
    FILE* fchk = fopen(path, "r");
    if (fchk) {
        fclose(fchk);
        log_error(logger, "%d - CREATE rechazado: ya existe %s", query_id, path);
        int res = ERROR_FILE_PREEXISTENTE; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        free(path);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // 4) Armar metadata inicial
    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    if (!meta) {
        log_error(logger, "%d - CREATE: sin memoria para metadata %s:%s", query_id, nombre_archivo, nombre_tag);
        int res = WTF_ERROR; // LISTO_ERR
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
        log_error(logger, " %d - CREATE: metadata inválida en %s", query_id, path);
        if (cfg) config_destroy(cfg);
        t_file_tag_metadata_destroy(meta);
        free(path);
        int res = WTF_ERROR; // LISTO_ERR
        send(socket_cliente, &res, sizeof(int), 0);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }
    config_destroy(cfg);

    log_info(logger, "##%d File Creado %s:%s", query_id, nombre_archivo, nombre_tag);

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

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores || list_size(valores) != 4) {
        log_error(logger, "handle_truncate: paquete invalido recibido");
        if(valores) list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &(int){0}, sizeof(int), 0); // Enviar error
        return;
    }

    char* nombre_archivo = (char*) list_get(valores, 0);
    char* nombre_tag = (char*) list_get(valores, 1);
    int nuevo_tamanio = *((int*) list_get(valores, 2));
    int query_id = *((int*) list_get(valores, 3));

    log_info(logger, "%d - TRUNCATE %s:%s a %d bytes", query_id, nombre_archivo, nombre_tag, nuevo_tamanio);

    if (nuevo_tamanio % block_size != 0) {
        if (nuevo_tamanio == 0) {
            // El caso de tamaño 0 siempre es valido
            // La consigna dice "múltiplo de bloque", y 0 es un múltiplo.
        } else {
            // Error : el tamaño debe ser un multiplo de block_size
            log_error(logger, "%d - Error: TRUNCATE %s:%s a tamaño %d NO es múltiplo de BLOCK_SIZE %d", 
                      query_id, nombre_archivo, nombre_tag, nuevo_tamanio, block_size);
            
            // Limpieza y respuesta de error
            list_destroy_and_destroy_elements(valores, free);
            send(socket_cliente, &(int){WTF_ERROR}, sizeof(int), 0); 
            return;
        }
    }

    char* path_meta = path_metadata(nombre_archivo, nombre_tag);
    if (!path_meta) {
        log_error(logger, "%d - TRUNCATE: sin memoria para path", query_id);
        list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &(int){0}, sizeof(int), 0);
        return;
    }

    // Verificar si el File:Tag existe
    if (access(path_meta, F_OK) == -1) {
        log_error(logger, "%d - Error: File / Tag inexistente: %s:%s", query_id, nombre_archivo, nombre_tag);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &(int){ERROR_FILE_INEXISTENTE}, sizeof(int), 0); // FILE_INEXISTENTE
        return;
    }

    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    t_file_tag_metadata_load(path_meta, meta);

    // Regla de negocio: No se puede truncar un archivo confirmado
    if (meta->state == COMMITED) {
        log_error(logger, "%d - Error: Escritura no permitida. %s:%s esta en estado COMMITED.", query_id, nombre_archivo, nombre_tag);
        t_file_tag_metadata_destroy(meta);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &(int){ERROR_ESCRITURA_NO_PERMITIDA}, sizeof(int), 0); // ESCRITURA_NO_PERMITIDA
        return;
    }

    // Decidir si agrandar o achicar
    if (nuevo_tamanio > (int)meta->size) {
        agrandar_file_tag(meta, nuevo_tamanio, query_id, logger);
    } else if (nuevo_tamanio < (int)meta->size) {
        achicar_file_tag(meta, nuevo_tamanio, query_id, logger);
    }
    // Si el tamaño es igual, no hacemos nada.

    // Actualizar el tamaño final en la metadata y guardarla
    meta->size = nuevo_tamanio;
    t_file_tag_metadata_save(path_meta, meta);

    log_info(logger, "## %d - File Truncado %s:%s - Tamaño: %d", query_id, nombre_archivo, nombre_tag, nuevo_tamanio);

    // Limpieza
    t_file_tag_metadata_destroy(meta);
    free(path_meta);
    list_destroy_and_destroy_elements(valores, free);

    // Responder OK al Worker
    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}


// TAG (Clonar File:Tag)
void handle_tag(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "TAG");

    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores) {
        log_error(logger, "handle_tag: recibir_paquete devolvió NULL");
        
        // Enviar error simple (int) como acordamos para mantener consistencia
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    // Esperamos 5 items: src_file, src_tag, dst_file, dst_tag, query_id
    if (list_size(valores) != 5) {
        log_error(logger, "handle_tag: paquete con cantidad de items incorrecta (%d)", list_size(valores));
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    char* src_file = (char*) list_get(valores, 0);
    char* src_tag  = (char*) list_get(valores, 1);
    char* dst_file = (char*) list_get(valores, 2);
    char* dst_tag  = (char*) list_get(valores, 3);
    int* query_id_p = (int*) list_get(valores, 4);
    int   query_id = *query_id_p;

    log_info(logger, "TAG %s:%s -> %s:%s (query_id=%d)", src_file, src_tag, dst_file, dst_tag, query_id);

    // Paths
    char* path_src = path_metadata(src_file, src_tag);
    char* path_dst = path_metadata(dst_file, dst_tag);
    if (!path_src || !path_dst) {
        log_error(logger, "handle_tag: path_metadata devolvió NULL");
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    // Si ya existe destino, rechazá (evita pisar)
    FILE* fchk = fopen(path_dst, "r");
    if (fchk) {
        fclose(fchk);
        log_error(logger, "handle_tag: destino ya existe (%s)", path_dst);
        
        // Enviamos el código de error específico
        int err = ERROR_FILE_PREEXISTENTE;
        send(socket_cliente, &err, sizeof(int), 0);
        
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        return;
    }

    // Cargar metadata origen
    t_file_tag_metadata* meta_src = t_file_tag_metadata_create(src_file, src_tag);
    if (!meta_src) {
        log_error(logger, "handle_tag: sin memoria para meta_src");
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }
    t_file_tag_metadata_load(path_src, meta_src);

    // Crear directorio destino y metadata
    crear_directorio_file_tag(dst_file, dst_tag);
    t_file_tag_metadata* meta_dst = t_file_tag_metadata_create(dst_file, dst_tag);
    if (!meta_dst) {
        log_error(logger, "handle_tag: sin memoria para meta_dst");
        t_file_tag_metadata_destroy(meta_src);
        free(path_src);
        free(path_dst);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    // Clonar campos (estado WIP)
    meta_dst->size        = meta_src->size;
    meta_dst->state       = WORK_IN_PROGRESS;
    meta_dst->block_count = meta_src->block_count;

    // Copiar la lista de bloques en memoria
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

    // Guardar metadata destino en disco
    t_file_tag_metadata_save(path_dst, meta_dst);

    // --- CORRECCIÓN CLAVE ---
    // Crear los hard links físicos en el nuevo directorio logical_blocks
    sincronizar_hardlinks_tag(dst_file, dst_tag, meta_dst);
    // ------------------------

    log_info(logger, "##%d Tag creado %s:%s", query_id, dst_file, dst_tag);

    // Liberar recursos
    t_file_tag_metadata_destroy(meta_src);
    t_file_tag_metadata_destroy(meta_dst);
    free(path_src);
    free(path_dst);
    list_destroy_and_destroy_elements(valores, free);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// COMMIT
void handle_commit(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "commit time");
    t_list* valores = recibir_paquete(socket_cliente);
    if (!valores || list_size(valores) != 3) {
        log_error(logger, "handle_commit: paquete invalido");
        if(valores) list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &(int){WTF_ERROR}, sizeof(int), 0);
        return;
    }

    char* nombre_archivo = (char*) list_get(valores, 0);
    char* nombre_tag     = (char*) list_get(valores, 1);
    int query_id         = *((int*)list_get(valores, 2));

    char* path_meta = path_metadata(nombre_archivo, nombre_tag);
    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    
    // Bloqueamos la metadata para toda la operacion de commit/deduplicacion
    //pthread_mutex_lock(&mutex_metadata); 
    t_file_tag_metadata_load(path_meta, meta);

    if (meta->state == COMMITED) {
        log_info(logger, "## %d - commit: %s:%s ya estaba en estado commited.", query_id, nombre_archivo, nombre_tag);
    } else {
        // --- logica de deduplicacion ---
        for (uint32_t i = 0; i < meta->block_count; i++) {
            int nro_bloque_actual = meta->block_numbers[i];
            
            // 1. bloquear acceso al bloque fisico para hashear
            pthread_mutex_lock(&mutexes_bloques_fisicos[nro_bloque_actual]);
            char* hash_actual = calcular_hash_bloque(nro_bloque_actual, logger);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[nro_bloque_actual]); // desbloquear despues de leer

            if (!hash_actual) continue; 

            // 2. buscar hash (esta funcion ya usa mutex_hash_index)
            int nro_bloque_existente = buscar_nro_bloque_por_hash(hash_actual, logger);

            if (nro_bloque_existente != -1 && nro_bloque_existente != nro_bloque_actual) {
                // ¡deduplicacion!handle_p
                log_info(logger, "## %d - deduplicacion de bloque: %s:%s bloque logico %u se reasigna de %d a %d",
                         query_id, nombre_archivo, nombre_tag, i, nro_bloque_actual, nro_bloque_existente);

                char* path_logico = string_from_format("%s/files/%s/%s/logical_blocks/%06u.dat", punto_montaje, nombre_archivo, nombre_tag, i);
                char* path_fisico_nuevo = string_from_format("%s/physical_blocks/block%04d.dat", punto_montaje, nro_bloque_existente);
                char* path_fisico_viejo = string_from_format("%s/physical_blocks/block%04d.dat", punto_montaje, nro_bloque_actual);

                // 3. transaccion de hard link y metadata (protegido por mutex_metadata externo)
                unlink(path_logico);
                link(path_fisico_nuevo, path_logico);
                
                meta->block_numbers[i] = nro_bloque_existente; // actualizacion de puntero

                // 4. liberar viejo bloque fisico y hash
                if (obtener_link_count(path_fisico_viejo) <= 1) {
                    liberar_bloque_fisico(fs, nro_bloque_actual); // usa mutex_bitmap
                    log_info(logger, "## %d - bloque fisico liberado: %d (por deduplicacion)", query_id, nro_bloque_actual);
                    
                    // remover del indice de hashes
                    pthread_mutex_lock(&mutex_hash_index); 
                    blocks_hash_index_remove_entry_for_block(punto_montaje, nro_bloque_actual, logger); 
                    pthread_mutex_unlock(&mutex_hash_index); 
                }

                free(path_logico);
                free(path_fisico_nuevo);
                free(path_fisico_viejo);

            } else if (nro_bloque_existente == -1) {
                agregar_hash_a_indice(hash_actual, nro_bloque_actual, logger); // usa mutex_hash_index
            }
            free(hash_actual);
        }
        // --- fin deduplicacion ---

        meta->state = COMMITED;
        // 5. guardar metadata (protegido por mutex_metadata externo)
        t_file_tag_metadata_save(path_meta, meta);
        log_info(logger, "## %d - Commit de File:Tag %s:%s", query_id, nombre_archivo, nombre_tag);
    }

    //pthread_mutex_unlock(&mutex_metadata); // liberar el lock que se tomo al inicio
    
    t_file_tag_metadata_destroy(meta);
    free(path_meta);
    list_destroy_and_destroy_elements(valores, free);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}


// READ_BLOCK
void handle_pagina_bloque(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000); // Retardo general

    t_list* valores = recibir_paquete(socket_cliente);
    op_code error_code_respuesta = WTF_ERROR;

    if (!valores || list_size(valores) != 4) {
        log_error(logger, "handle_read_block: Paquete inválido (esperaba 3 items).");
        if(valores) list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    int query_id = *((int*) list_get(valores, 0));
    char* nombre_archivo = (char*) list_get(valores, 1);
    char* nombre_tag     = (char*) list_get(valores, 2);
    int nro_bloque_logico = *((int*) list_get(valores, 3));

    log_info(logger, "READ_BLOCK %s:%s - Bloque Logico: %d", nombre_archivo, nombre_tag, nro_bloque_logico);

    char* path_meta = path_metadata(nombre_archivo, nombre_tag);

    if (access(path_meta, F_OK) == -1) {
        log_error(logger, "Error READ_BLOCK: File / Tag inexistente: %s:%s", nombre_archivo, nombre_tag);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        int err = ERROR_FILE_INEXISTENTE;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    t_file_tag_metadata* meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    t_file_tag_metadata_load(path_meta, meta);
    free(path_meta);

    if (nro_bloque_logico < 0 || nro_bloque_logico >= (int)meta->block_count) {
        log_error(logger, "Error READ_BLOCK: Lectura fuera de límite. Bloque %d solicitado, archivo tiene %u bloques (%s:%s).", nro_bloque_logico, meta->block_count, nombre_archivo, nombre_tag);
        t_file_tag_metadata_destroy(meta);
        list_destroy_and_destroy_elements(valores, free);
        int err = ERROR_FUERA_DE_LIMITE;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    int nro_bloque_fisico = meta->block_numbers[nro_bloque_logico];
    t_file_tag_metadata_destroy(meta);

    if (nro_bloque_fisico < 0 || nro_bloque_fisico >= cant_bloques) {
        log_error(logger, "Error READ_BLOCK: Bloque físico %d fuera de rango (Total FS: %d). Corrupción de metadata en %s:%s", 
                  nro_bloque_fisico, cant_bloques, nombre_archivo, nombre_tag);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR; // O un código de error de integridad
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }


    pthread_mutex_lock(&mutexes_bloques_fisicos[nro_bloque_fisico]); // bloqueo el acceso al archivo .dat


    char path_bloque_fisico[512];
    snprintf(path_bloque_fisico, sizeof(path_bloque_fisico), "%s/physical_blocks/block%04d.dat", punto_montaje, nro_bloque_fisico);

    usleep(retardo_aceso_bloque * 1000); // Retardo de acceso

    FILE* fp = fopen(path_bloque_fisico, "rb"); // "rb" para lectura binaria
    if (fp == NULL) {
        log_error(logger, "[Storage] - Error READ_BLOCK: No se pudo abrir (fopen) el bloque físico %d (%s): %s", nro_bloque_fisico, path_bloque_fisico, strerror(errno));
        pthread_mutex_unlock(&mutexes_bloques_fisicos[nro_bloque_fisico]);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    char* buffer_bloque = malloc(block_size);
    size_t bytes_leidos = fread(buffer_bloque, 1, block_size, fp); // Leer 1 byte, block_size veces
    fclose(fp);

    pthread_mutex_unlock(&mutexes_bloques_fisicos[nro_bloque_fisico]); // desbloqueo el acceso

    if (bytes_leidos != (size_t)block_size) { // fread devuelve size_t
        log_error(logger, "READ_BLOCK: Lectura incompleta (fread) del bloque físico %d (leídos %zu, esperados %d)", nro_bloque_fisico, bytes_leidos, block_size);
        free(buffer_bloque);
        list_destroy_and_destroy_elements(valores, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    log_info(logger, "##%d Bloque Lógico Leído %s:%s Número de Bloque: %d",query_id,nombre_archivo, nombre_tag, nro_bloque_logico);

    // Enviar contenido al Worker (igual que antes)
    t_paquete* paquete_respuesta = malloc(sizeof(t_paquete));
    paquete_respuesta->codigo_operacion = LISTO_OK;
    crear_buffer(paquete_respuesta);
    agregar_a_paquete(paquete_respuesta, buffer_bloque, block_size);

    if (enviar_paquete(paquete_respuesta, socket_cliente) < 0) {
        log_error(logger, "Error enviando contenido del bloque %d al worker (%s:%s)", nro_bloque_logico, nombre_archivo, nombre_tag);
    }

    eliminar_paquete(paquete_respuesta);

    free(buffer_bloque);
    list_destroy_and_destroy_elements(valores, free);
}


void handle_write_block(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    
    int resultado = WTF_ERROR;
    t_file_tag_metadata* meta = NULL;
    char* path_meta = NULL;

    t_list* valores = recibir_paquete(socket_cliente);
    // Esperamos: file, tag, nro_bloque_logico, contenido, query_id
    if (!valores || list_size(valores) != 5) { 
        if (valores) list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &resultado, sizeof(int), 0); 
        return;
    }

    char* nombre_archivo   = (char*) list_get(valores, 0);
    char* nombre_tag       = (char*) list_get(valores, 1);
    int   nro_bloque_logico = *((int*)  list_get(valores, 2));
    char* contenido        = (char*) list_get(valores, 3);
    int   query_id         = *((int*)  list_get(valores, 4));

    path_meta = path_metadata(nombre_archivo, nombre_tag);
    if (!path_meta) {
        log_error(logger, "## %d - WRITE_BLOCK: sin memoria para path metadata", query_id);
        list_destroy_and_destroy_elements(valores, free);
        send(socket_cliente, &resultado, sizeof(int), 0);
        return;
    }

    // 1) Verificar existencia del File:Tag
    if (access(path_meta, F_OK) == -1) {
        log_error(logger, "## %d - Error: File / Tag inexistente: %s:%s", query_id, nombre_archivo, nombre_tag);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        resultado = ERROR_FILE_INEXISTENTE;
        send(socket_cliente, &resultado, sizeof(int), 0);
        return;
    }

    // 2) Crear y cargar metadata
    meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    t_file_tag_metadata_load(path_meta, meta);

    // 3) Validar estado (no COMMITED)
    if (meta->state == COMMITED) {
        log_error(logger, "## %d - Error: Escritura no permitida. %s:%s está COMMITED.", query_id, nombre_archivo, nombre_tag);
        t_file_tag_metadata_destroy(meta);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        resultado = ERROR_ESCRITURA_NO_PERMITIDA;
        send(socket_cliente, &resultado, sizeof(int), 0);
        return;
    }

    // 4) Validar índice de bloque lógico
    if (nro_bloque_logico < 0 || (uint32_t)nro_bloque_logico >= meta->block_count) {
        log_error(logger, "## %d - Error: Escritura fuera de límite. Bloque %d no asignado", query_id, nro_bloque_logico);
        t_file_tag_metadata_destroy(meta);
        free(path_meta);
        list_destroy_and_destroy_elements(valores, free);
        resultado = ERROR_FUERA_DE_LIMITE;
        send(socket_cliente, &resultado, sizeof(int), 0);
        return;
    }

    // 5) Ejecutar WRITE (directo o CoW)
    int rc = write_block_file_tag(nombre_archivo, nombre_tag, nro_bloque_logico, block_size, contenido, meta, query_id);

    if (rc == 0) {
        // Guardar cambios en metadata (si hubo CoW)
        t_file_tag_metadata_save(path_meta, meta);
        resultado = LISTO_OK;
        // El log de éxito "Bloque Lógico Escrito" ya se hace dentro de write_block_file_tag según consigna
    } else if (rc == ERROR_ESPACIO_INSUFICIENTE) {
        resultado = ERROR_ESPACIO_INSUFICIENTE;
        log_error(logger, "## %d - Error: Espacio insuficiente en WRITE_BLOCK", query_id);
    } else if (rc == ERROR_FUERA_DE_LIMITE) {
        resultado = ERROR_FUERA_DE_LIMITE;
    } else if (rc == ERROR_ESCRITURA_NO_PERMITIDA) {
        resultado = ERROR_ESCRITURA_NO_PERMITIDA;
    } else {
        resultado = WTF_ERROR;
        log_error(logger, "## %d - Error genérico en WRITE_BLOCK (rc=%d)", query_id, rc);
    }

    t_file_tag_metadata_destroy(meta);
    free(path_meta);
    list_destroy_and_destroy_elements(valores, free);
    
    send(socket_cliente, &resultado, sizeof(int), 0);
}


// DELETE
void handle_delete(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "DELETE");

    t_list* args = recibir_paquete(socket_cliente);
    if (!args || list_size(args) < 3) {
        log_error(logger, "handle_delete: paquete inválido");
        if (args) list_destroy_and_destroy_elements(args, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    // obtener parámetros
    char* nombre_archivo = (char*) list_get(args, 0);
    char* nombre_tag     = (char*) list_get(args, 1);
    int   query_id       = *((int*) list_get(args, 2));

    log_info(logger, "DELETE %s:%s (query %d)", nombre_archivo, nombre_tag, query_id);

    // Proteger tag especial initial_file:BASE (no debe borrarse)
    if (strcmp(nombre_archivo, "initial_file") == 0 && strcmp(nombre_tag, "BASE") == 0) {
        log_warning(logger, "## %d - DELETE rechazado: intento de eliminar initial_file:BASE prohibido", query_id);
        int err = WTF_ERROR;
        list_destroy_and_destroy_elements(args, free);
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    char* dir_tag = NULL;
    char* path_meta = NULL;

    dir_tag = string_from_format("%s/files/%s/%s", punto_montaje, nombre_archivo, nombre_tag);
    if (!dir_tag) {
        log_error(logger, "%d - DELETE: sin memoria para dir_tag", query_id);
        list_destroy_and_destroy_elements(args, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    path_meta = path_metadata(nombre_archivo, nombre_tag); // "%s/files/%s/%s/metadata.cfg"
    if (!path_meta) {
        log_error(logger, "%d - DELETE: sin memoria para path metadata", query_id);
        free(dir_tag);
        list_destroy_and_destroy_elements(args, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    if (access(path_meta, F_OK) != 0) {
        log_error(logger, "%d - Error: File/Tag inexistente: %s:%s", query_id, nombre_archivo, nombre_tag);
        free(dir_tag);
        free(path_meta);
        list_destroy_and_destroy_elements(args, free);
        int err = ERROR_FILE_INEXISTENTE;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    t_file_tag_metadata* meta = NULL;
    meta = t_file_tag_metadata_create(nombre_archivo, nombre_tag);
    if (!meta) {
        log_error(logger, "%d - DELETE: sin memoria para metadata", query_id);
        free(dir_tag);
        free(path_meta);
        list_destroy_and_destroy_elements(args, free);
        int err = WTF_ERROR;
        send(socket_cliente, &err, sizeof(int), 0);
        return;
    }

    // Cargar metadata (usa mutex_metadata internamente)
    t_file_tag_metadata_load(path_meta, meta);

    // Copiar lista de bloques a memoria local bajo mutex_metadata y eliminar metadata en disco
    int* blocks_copy = NULL;
    uint32_t blocks_count = meta->block_count;

    pthread_mutex_lock(&mutex_metadata);
    if (blocks_count > 0 && meta->block_numbers) {
        blocks_copy = malloc(sizeof(int) * blocks_count);
        if (blocks_copy) {
            memcpy(blocks_copy, meta->block_numbers, sizeof(int) * blocks_count);
        } else {
            log_error(logger, "%d - DELETE: sin memoria para copia de bloques", query_id);
            pthread_mutex_unlock(&mutex_metadata);
            t_file_tag_metadata_destroy(meta);
            free(path_meta);
            free(dir_tag);
            list_destroy_and_destroy_elements(args, free);
            int err = WTF_ERROR;
            send(socket_cliente, &err, sizeof(int), 0);
            return;
        }
    }

    // Intentar eliminar/metadato del disco (hacer visible la eliminación)
    if (remove(path_meta) != 0) {
        log_warning(logger, "%d - DELETE: no se pudo eliminar metadata %s: %s", query_id, path_meta, strerror(errno));
        // aunque no se pueda eliminar, continuamos con la limpieza lógica; la persistencia puede fallar
    }
    pthread_mutex_unlock(&mutex_metadata);

    // Ya no necesitamos meta->block_numbers (la copia está en blocks_copy)
    t_file_tag_metadata_destroy(meta);

    // Iterar sobre cada bloque lógico (usando blocks_copy) y liberar hard link y bloque físico si corresponde
    if (blocks_copy && blocks_count > 0) {
        for (uint32_t i = 0; i < blocks_count; ++i) {
            int nro_bloque_fisico = blocks_copy[i];
            // Construir paths
            char* path_bloque_logico = string_from_format("%s/logical_blocks/%06u.dat", dir_tag, i);
            char* path_bloque_fisico = string_from_format("%s/physical_blocks/block%04d.dat", punto_montaje, nro_bloque_fisico);

            if (!path_bloque_logico || !path_bloque_fisico) {
                log_error(logger, "%d - DELETE: sin memoria para paths en i=%u", query_id, i);
                free(path_bloque_logico);
                free(path_bloque_fisico);
                continue;
            }

            // Eliminamos el hard link lógico
            if (unlink(path_bloque_logico) == 0) {
                log_info(logger, "## %d - hard link eliminado: %s:%s - bloque lógico %u al bloque físico %d",
                         query_id, nombre_archivo, nombre_tag, i, nro_bloque_fisico);

                // Verificar si el bloque físico quedó sin referencias (solo queda physical_blocks)
                if (obtener_link_count(path_bloque_fisico) <= 1) {
                    // liberar_bloque_fisico hace locking interno sobre mutex_bitmap
                    liberar_bloque_fisico(fs, nro_bloque_fisico);

                    // Actualizar índice de hashes (esta función puede usar mutex_hash_index internamente)
                    pthread_mutex_lock(&mutex_hash_index);
                    int rem_res = blocks_hash_index_remove_entry_for_block(punto_montaje, nro_bloque_fisico, logger);
                    if (rem_res != 0) {
                        log_warning(logger, "%d - blocks_hash_index_remove_entry_for_block falló para bloque %d (retval=%d)",
                                    query_id, nro_bloque_fisico, rem_res);
                    }
                    pthread_mutex_unlock(&mutex_hash_index);

                    log_info(logger, "## %d - Bloque Físico Liberado Número de Bloque: %d", query_id, nro_bloque_fisico);
                } else {
                    log_debug(logger, "%d - Bloque físico %d todavía referenciado (links=%ld)", query_id, nro_bloque_fisico, obtener_link_count(path_bloque_fisico));
                }
            } else {
                log_warning(logger, "## %d - No se pudo eliminar hardlink lógico %s: %s", query_id, path_bloque_logico, strerror(errno));
            }

            free(path_bloque_logico);
            free(path_bloque_fisico);
        }
        free(blocks_copy);
    }

    // Intentar eliminar el directorio logical_blocks y limpiar residuos
    char* dir_logical = string_from_format("%s/logical_blocks", dir_tag);
    if (dir_logical) {
        // intentamos eliminar recursivamente (si quedan archivos, los eliminamos)
        DIR* d = opendir(dir_logical);
        if (d) {
            struct dirent* entry;
            while ((entry = readdir(d)) != NULL) {
                if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
                char* to_remove = string_from_format("%s/%s", dir_logical, entry->d_name);
                if (to_remove) {
                    if (unlink(to_remove) == 0) {
                        log_debug(logger, "DELETE: eliminado residual %s", to_remove);
                    } else {
                        log_warning(logger, "DELETE: no se pudo eliminar residual %s (%s)", to_remove, strerror(errno));
                    }
                    free(to_remove);
                }
            }
            closedir(d);
        }
        if (rmdir(dir_logical) != 0) {
            // puede fallar si aún quedan ficheros o permisos
            log_debug(logger, "DELETE: no se pudo rmdir %s: %s", dir_logical, strerror(errno));
        }
        free(dir_logical);
    }

    // Intentar eliminar el directorio del tag
    if (rmdir(dir_tag) != 0) {
        log_debug(logger, "DELETE: no se pudo rmdir %s: %s", dir_tag, strerror(errno));
        // Intentamos eliminar recursivamente su contenido (si queda algo)
        DIR* d2 = opendir(dir_tag);
        if (d2) {
            struct dirent* entry2;
            while ((entry2 = readdir(d2)) != NULL) {
                if (strcmp(entry2->d_name, ".") == 0 || strcmp(entry2->d_name, "..") == 0) continue;
                char* path_rem = string_from_format("%s/%s", dir_tag, entry2->d_name);
                if (path_rem) {
                    // Intentamos borrar (directorio o archivo)
                    if (unlink(path_rem) == 0) {
                        log_debug(logger, "DELETE: eliminado residual %s", path_rem);
                    } else {
                        // si es dir, intentar rmdir
                        rmdir(path_rem);
                    }
                    free(path_rem);
                }
            }
            closedir(d2);
            if (rmdir(dir_tag) != 0) {
                log_warning(logger, "%d - DELETE: no se pudo eliminar directorio tag %s: %s", query_id, dir_tag, strerror(errno));
            }
        } else {
            log_warning(logger, "%d - DELETE: no se pudo abrir directorio tag %s para limpieza: %s", query_id, dir_tag, strerror(errno));
        }
    } else {
        log_info(logger, "## %d - Tag Eliminado %s:%s", query_id, nombre_archivo, nombre_tag);
    }

    // Liberar metadata en memoria ya se hizo; respondemos OK
    free(dir_tag);
    free(path_meta);
    list_destroy_and_destroy_elements(args, free);

    int resultado_ok = LISTO_OK;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

// HANDSHAKE_STORAGE
void handle_handshake_storage(int socket_cliente, t_log* logger) {
    usleep(retardo_operacion * 1000);
    log_info(logger, "Recibí HANDSHAKE_STORAGE de un Worker (fd=%d)", socket_cliente);

    char* id = recibir_nombre(socket_cliente, logger);
    if (!id) {
        log_error(logger,
                  "handle_handshake_storage: recibir_nombre devolvió NULL (fd=%d)",
                  socket_cliente);
        return;
    }

    registrar_worker_storage(socket_cliente, id, logger);
    free(id);   // igual que en MASTER: adentro ya hicimos strdup

    t_paquete* paquete = malloc(sizeof(t_paquete));
    if (!paquete) {
        log_error(logger, "handle_handshake_storage: malloc paquete fallo");
        return;
    }

    paquete->codigo_operacion = HANDSHAKE_WORKER;
    crear_buffer(paquete);

    cargar_int_buffer(paquete->buffer, block_size);

    enviar_paquete(paquete, socket_cliente);
    eliminar_paquete(paquete);
}




