#include "worker.h"
#include <op_code.h>
#include <protocolo.h>
#include <commons/log.h>
#include <socket_utils.h>
#include <pthread.h>
#include <semaphore.h>
#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>
#include <ctype.h>
#include <memoria.h>

extern int retardo_memoria;
extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;

extern t_list* lista_query_data;

pthread_mutex_t mutex_query_data = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_query = PTHREAD_MUTEX_INITIALIZER;
extern pthread_mutex_t mutex_marcos;

void handshake_worker_storage(t_log* logger, char* identificador){
    t_paquete *paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = HANDSHAKE_STORAGE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(identificador) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, identificador, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2 * sizeof(int);

	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_storage, a_enviar, bytes, 0);
    free(a_enviar);
	eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    if (cod_op != HANDSHAKE_WORKER){
        log_error(logger, "No recibí handshake de Storage");
        exit(EXIT_FAILURE);
    }

    t_list* lista = recibir_paquete(socket_storage);
    int* bloque = list_get(lista, 0);
    block_size = *bloque;

    list_destroy_and_destroy_elements(lista, free);
}

void handshake_worker_master(t_log* logger, char* identificador){
    t_paquete *paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = HANDSHAKE_MASTER;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(identificador) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, identificador, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2 * sizeof(int);

	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_master, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

t_query recibir_query(int socket_master){
    t_query aux_query;

    t_list* query_control = recibir_paquete(socket_master);
    int* aux_qid = list_get(query_control, 0);
    char* path_recibido = list_get(query_control, 1);
    int* aux_pc = list_get(query_control, 2);

    aux_query.qid = *aux_qid;
    aux_query.pc  = *aux_pc;
    aux_query.path_query = strdup(path_recibido);  // <<-- COPIA PROPIA

    // liberá SOLO la lista original
    list_destroy_and_destroy_elements(query_control, free);
    return aux_query;
}

t_list* cargar_instrucciones(char* path_script, t_log* logger) {
    FILE* archivo_pseudo = fopen(path_script, "r");
    if (!archivo_pseudo) {
        if (logger) log_error(logger, "No se pudo abrir %s", path_script);
        return NULL;
    }
    
    t_list* instrucciones = list_create();
    if (!instrucciones) { 
        fclose(archivo_pseudo); 
        return NULL; 
    }

    char* linea = NULL; 
    size_t len = 0;

    while (getline(&linea, &len, archivo_pseudo) != -1) {

        char* linea_procesada = strdup(linea);

        string_trim_right(&linea_procesada);

        if (linea_procesada[0] != '\0') { // por las dudas, evitamos vacías
            list_add(instrucciones, linea_procesada); 
        } else {
            free(linea_procesada);  // liberar si está vacía
        }
    }

    if (linea) free(linea);
    fclose(archivo_pseudo);

    return instrucciones;
}

void free_query_data(t_query_data* query) {
    if (!query) return;
    free(query->path);
    if (query->instrucciones)
        list_destroy_and_destroy_elements(query->instrucciones, free);
    free(query);
}

t_query_data* query_data_cargar_o_guardar(int qid, char* path_script, t_log* logger) {

    pthread_mutex_lock(&mutex_query_data);

    if (!lista_query_data) {
        lista_query_data = list_create();
    }

    // 1) Buscamos si ya está cacheada
    t_query_data* encontrada = NULL;

    int n = list_size(lista_query_data);
    for (int i = 0; i < n; i++) {
        t_query_data* q = list_get(lista_query_data, i);
        if (q && q->qid == qid) {
            encontrada = q;
            break;
        }
    }

    if (encontrada) {
        // Ya la teníamos en cache
        if (strcmp(encontrada->path, path_script) != 0) {
            // CASO BORDE: mismo qid pero path distinto
            log_warning(logger,
                        "query_data_cargar_o_guardar: QID %d ya estaba con path '%s' y ahora llega '%s'. Recargo instrucciones.",
                        qid, encontrada->path, path_script);

            // Volamos lo anterior y recargamos
            if (encontrada->instrucciones) {
                list_destroy_and_destroy_elements(encontrada->instrucciones, free);
            }
            free(encontrada->path);

            encontrada->path = strdup(path_script);
            encontrada->instrucciones = cargar_instrucciones(path_script, logger);

            if (!encontrada->instrucciones) {
                log_error(logger,
                          "query_data_cargar_o_guardar: fallo recargando instrucciones para QID %d",
                          qid);
                pthread_mutex_unlock(&mutex_query_data);
                return NULL;
            }
        }

        pthread_mutex_unlock(&mutex_query_data);
        return encontrada;
    }

    // 2) No existe: crear nueva entrada
    t_query_data* nuevo = malloc(sizeof(t_query_data));
    if (!nuevo) {
        pthread_mutex_unlock(&mutex_query_data);
        return NULL;
    }

    nuevo->qid = qid;
    nuevo->path = strdup(path_script);
    nuevo->instrucciones = cargar_instrucciones(path_script, logger);

    if (!nuevo->path || !nuevo->instrucciones) {
        log_error(logger,
                  "query_data_cargar_o_guardar: fallo cargando instrucciones para QID %d (path %s)",
                  qid, path_script);
        if (nuevo->path) free(nuevo->path);
        if (nuevo->instrucciones) list_destroy_and_destroy_elements(nuevo->instrucciones, free);
        free(nuevo);
        pthread_mutex_unlock(&mutex_query_data);
        return NULL;
    }

    list_add(lista_query_data, nuevo);

    pthread_mutex_unlock(&mutex_query_data);
    return nuevo;
}

t_query_data* query_data_cargar_simple(int qid, const char* path_script, t_log* logger) {
    t_query_data* q = malloc(sizeof(t_query_data));
    if (!q) return NULL;

    q->qid = qid;
    q->path = strdup(path_script);
    q->instrucciones = cargar_instrucciones(path_script, logger);

    if (!q->instrucciones) {
        free(q->path);
        free(q);
        return NULL;
    }

    return q;
}




int ejecutar_instruccion(int query_id, char* linea_original, t_log* logger, int pc) {
    // ================== 0) Validación y copia de trabajo ==================
    if (linea_original == NULL) return -1;

    char* linea_trabajo = strdup(linea_original);
    if (!linea_trabajo) return -1;

    string_trim(&linea_trabajo);
    if (linea_trabajo[0] == '\0') { 
        free(linea_trabajo); 
        return 0; 
    }

    char* cursor = linea_trabajo;

    // ================== 1) Tomar OPCODE ==================
    while (*cursor == ' ' || *cursor == '\t') cursor++;
    char* inicio_opcode = cursor;
    while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
    
    char caracter_guardado = *cursor;
    *cursor = '\0';
    char* opcode = inicio_opcode;
    if (caracter_guardado != '\0') cursor++;

    // ================== 2) RAMAS POR OPCODE ==================

    // ---------- END ----------
    if (string_equals_ignore_case(opcode, "END")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        free(linea_trabajo);
        return 1; // 1 = FIN EXITOSO
    }

    // ---------- CREATE ----------
    if (string_equals_ignore_case(opcode, "CREATE")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Parsing
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag) {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Ejecución
        int resultado = storage_create(nombre_archivo, nombre_tag, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo); // LIBERAR ANTES DE SALIR POR ERROR
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- TRUNCATE ----------
    if (string_equals_ignore_case(opcode, "TRUNCATE")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Parsing Archivo
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; } 
        else { /* Fin de string inesperado si falta tamaño */ }

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Parsing Tamaño
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_tam = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        int nuevo_tamanio = atoi(inicio_tam);

        // Ejecución
        int resultado = storage_truncate(nombre_archivo, nombre_tag, nuevo_tamanio, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- WRITE ----------
    if (string_equals_ignore_case(opcode, "WRITE")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Parsing File:Tag
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; }

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Parsing Dirección Base
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_base = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; }
        int base_direccion = atoi(inicio_base);

        // Parsing Contenido (Resto de la línea)
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* contenido = cursor;
        // Trim manual del final por si quedó basura
        int len = strlen(contenido);
        while(len > 0 && (contenido[len-1] == '\n' || contenido[len-1] == ' ')) contenido[--len] = '\0';

        // Ejecución (Ahora captura el retorno de memoria_write)
        int resultado = memoria_write(nombre_archivo, nombre_tag, base_direccion, contenido, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- READ ----------
    if (string_equals_ignore_case(opcode, "READ")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Parsing File:Tag
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; }

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Parsing Base
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_base = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; }
        int base_direccion = atoi(inicio_base);

        // Parsing Tamaño
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_tam = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';
        int tamanio_lectura = atoi(inicio_tam);

        char* buffer_dummy = NULL;
        
        // Ejecución
        int resultado = memoria_read(nombre_archivo, nombre_tag, base_direccion, tamanio_lectura, query_id, &buffer_dummy);
        // Nota: memoria_read se encarga de enviar al Master, buffer_dummy no se usa acá.
        
        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- TAG ----------
    if (string_equals_ignore_case(opcode, "TAG")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Parsing Origen
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_src = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        if (*cursor != '\0') { *cursor = '\0'; cursor++; }

        char* c1 = strchr(inicio_src, ':');
        if (!c1) { free(linea_trabajo); return -1; }
        *c1 = '\0';
        char* archivo_origen = inicio_src;
        char* tag_origen  = c1 + 1;

        // Parsing Destino
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_dst = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        char* c2 = strchr(inicio_dst, ':');
        if (!c2) { free(linea_trabajo); return -1; }
        *c2 = '\0';
        char* archivo_destino = inicio_dst;
        char* tag_destino  = c2 + 1;

        // Ejecución
        int resultado = storage_tag(archivo_origen, tag_origen, archivo_destino, tag_destino, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- COMMIT ----------
    if (string_equals_ignore_case(opcode, "COMMIT")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Ejecución
        int resultado = storage_commit(nombre_archivo, nombre_tag, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- FLUSH ----------
    if (string_equals_ignore_case(opcode, "FLUSH")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // Ejecución
        int resultado = memoria_flush(nombre_archivo, nombre_tag, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo); // IMPORTANTE LIBERAR
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- DELETE ----------
    if (string_equals_ignore_case(opcode, "DELETE")) {
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos) { free(linea_trabajo); return -1; }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        int resultado = storage_delete(nombre_archivo, nombre_tag, query_id);

        if (resultado != LISTO_OK){
            free(linea_trabajo);
            return resultado;
        }

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- DEFAULT ----------
    free(linea_trabajo);
    return -1;
}

// ======= ESTAS SON TODAS LAS INSTRUCCION Q HAY + ACLARACION DE A QUIEN AFECTA (memoria interna/storage) =======
//Create terminado
int storage_create(char* nombre_archivo, char* nombre_tag, int query_id){
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_CREATE;
    crear_buffer(paquete); 

    cargar_string_buffer(paquete->buffer, nombre_archivo);
    cargar_string_buffer(paquete->buffer, nombre_tag);
    cargar_int_buffer(paquete->buffer, query_id);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    
    if(cod_op != LISTO_OK){
        loguear_error_storage(cod_op, query_id, nombre_archivo, nombre_tag, logger);
        return cod_op; // Detiene el worker porque la función es void y no puede reportar fallo al interprete
    }
    return LISTO_OK;
}

//Truncate terminado
int storage_truncate(char* nombre_archivo, char* nombre_tag, int nuevo_tamanio, int query_id){
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_TRUNCATE;
    crear_buffer(paquete); 

    cargar_string_buffer(paquete->buffer, nombre_archivo);
    cargar_string_buffer(paquete->buffer, nombre_tag);
    cargar_int_buffer(paquete->buffer, nuevo_tamanio);
    cargar_int_buffer(paquete->buffer, query_id);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    
    if(cod_op != LISTO_OK){
        loguear_error_storage(cod_op, query_id, nombre_archivo, nombre_tag, logger);
        return cod_op;
    } else {
        log_info(logger, "## Query %d: TRUNCATE %s:%s OK", query_id, nombre_archivo, nombre_tag);
        return LISTO_OK;
    }
}

int memoria_write(char* nombre_archivo, char* nombre_tag, int base_direccion, char* contenido, int query_id){
    int tamanio = (int)strlen(contenido);
    return escribir_bytes(nombre_archivo, nombre_tag, base_direccion, (void*)contenido, tamanio, logger, query_id);
}

int memoria_read(char* nombre_archivo, char* nombre_tag, int base_direccion, int tamanio_lectura, int query_id, char* buffer_leido){
    (void)buffer_leido; // no lo usamos en la variante que responde al Master
    if (tamanio_lectura <= 0) return;
    return leer_bytes_y_enviar(nombre_archivo, nombre_tag, base_direccion, tamanio_lectura, socket_master, logger, query_id);
}

//Tag terminado
int storage_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, int query_id){
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_TAG;
    crear_buffer(paquete); 

    cargar_string_buffer(paquete->buffer, src_file);
    cargar_string_buffer(paquete->buffer, src_tag);
    cargar_string_buffer(paquete->buffer, dst_file);
    cargar_string_buffer(paquete->buffer, dst_tag);
    cargar_int_buffer(paquete->buffer, query_id);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    
    if(cod_op != LISTO_OK){
        loguear_error_storage(cod_op, query_id, src_file, src_tag, logger); // Usamos src para el log
        return cod_op;
    } 

    return LISTO_OK;
}

int storage_commit(char* nombre_archivo, char* nombre_tag, int query_id){
    
    int resultado = memoria_flush(nombre_archivo, nombre_tag, query_id);

    if (resultado != LISTO_OK) {
        log_error(logger, "## Query %d: Falló FLUSH previo a COMMIT. Error: %d", query_id, resultado);
        return resultado; 
    }

    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_COMMIT;
    crear_buffer(paquete); 

    cargar_string_buffer(paquete->buffer, nombre_archivo);
    cargar_string_buffer(paquete->buffer, nombre_tag);
    cargar_int_buffer(paquete->buffer, query_id);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    
    if (cod_op != LISTO_OK){
        loguear_error_storage(cod_op, query_id, nombre_archivo, nombre_tag, logger);
        return cod_op;
    }
    log_info(logger, "## %d - Commit de File:Tag %s:%s OK", query_id, nombre_archivo, nombre_tag);
    return LISTO_OK;
}

// --- helper: flush de una lista (un solo File:Tag) ---
int flush_lista_paginas(t_list* lista, int qid) {
    if (!lista) return LISTO_OK;

    for (int i = 0; i < list_size(lista); i++) {
        t_pagina* pag = list_get(lista, i);
        if (!pag) continue;

        if (pag->presente && pag->modificada) {
            // costo de acceso a memoria interna antes del write-back
            usleep(retardo_memoria * 1000);
            int resultado = escribir_pagina_en_storage(pag, qid);

            if (resultado != LISTO_OK){
                // DESPUES CHEQUEAMOS SI NO HAY Q AGREGAR UN MODIFICADA = FALSE;
                return resultado;
            }

            pag->modificada = false;

            log_info(logger, "## Query %d: FLUSH - %s:%s - Página %d (Marco %d) persistida", qid, pag->file, pag->tag, pag->nro_pagina, pag->marco);
        }
    }
    return LISTO_OK;
}

// --- FLUSH de un File:Tag ---
int memoria_flush(char* nombre_archivo, char* nombre_tag, int query_id) {
    if (!nombre_archivo || !nombre_tag) return LISTO_OK;

    char* key = string_from_format("%s:%s", nombre_archivo, nombre_tag);

    pthread_mutex_lock(&mutex_tablas_paginas);
    t_list* lista = dictionary_get(tablas_paginas, key);
    pthread_mutex_unlock(&mutex_tablas_paginas);

    int resultado = LISTO_OK;

    if (lista) {
        resultado = flush_lista_paginas(lista, query_id);
    }
    free(key);
    return resultado;
}

// --- FLUSH de TODO lo sucio (todas las entradas del diccionario) ---
void memoria_flush_todos(int qid) {

    pthread_mutex_lock(&mutex_marcos);

    log_info(logger, "FLUSH_TODOS: Iniciando flush de todas las páginas modificadas para Query %d", qid);

    for (int i = 0; i < cant_marcos; i++) {
        t_pagina* pag = tabla_marcos[i];
        if (!pag) continue;

        // Solo nos interesan las páginas presentes y modificadas
        if (!pag->presente || !pag->modificada) continue;

        log_info(logger,
                 "FLUSH_TODOS: Query %d -> escribiendo %s:%s (pagina %d, marco %d)",
                 qid, pag->file, pag->tag, pag->nro_pagina, pag->marco);

        // IMPORTANTE:
        // escribir_pagina_en_storage NO toca tabla_marcos ni tablas_paginas
        int rta = escribir_pagina_en_storage(pag, qid);

        if (rta != LISTO_OK) {
            log_error(logger,
                      "FLUSH_TODOS: Error %d al escribir %s:%s (pagina %d, marco %d) durante desalojo de Query %d",
                      rta, pag->file, pag->tag, pag->nro_pagina, pag->marco, qid);
            // Podés decidir si querés seguir o cortar; por ahora seguimos.
        } else {
            pag->modificada = false;  // ya está en disco
        }
    }

    log_info(logger, "FLUSH_TODOS: Finalizado flush para Query %d", qid);

    pthread_mutex_unlock(&mutex_marcos);
}
//Delete terminado
int storage_delete(char* nombre_archivo, char* nombre_tag, int query_id){
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_DELETE;
    crear_buffer(paquete); 

    cargar_string_buffer(paquete->buffer, nombre_archivo);
    cargar_string_buffer(paquete->buffer, nombre_tag);
    cargar_int_buffer(paquete->buffer, query_id);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);
    
    if(cod_op != LISTO_OK){
        loguear_error_storage(cod_op, query_id, nombre_archivo, nombre_tag, logger);
        return cod_op;
    }
    return LISTO_OK;
}


// Manejo de errores
// Loguea el error recibido de storage y devuelve -1
// posiblemente hay que modificarlo para le caso de falta de espacio para que master pueda reencolar la query

void loguear_error_storage(int cod_op, int query_id, char* file, char* tag, t_log* logger) {
    char* error_desc;

    switch (cod_op) {
        case ERROR_FILE_INEXISTENTE:
            error_desc = "File o Tag inexistente";
            break;
        case ERROR_FILE_PREEXISTENTE:
            error_desc = "Archivo o Tag ya existe";
            break;
        case ERROR_ESCRITURA_NO_PERMITIDA:
            error_desc = "Escritura no permitida (COMMITED)";
            break;
        case ERROR_FUERA_DE_LIMITE:
            error_desc = "Lectura/Escritura fuera de limite";
            break;
        case ERROR_ESPACIO_INSUFICIENTE:
            error_desc = "Espacio insuficiente en FS";
            break;
        default:
            error_desc = "Error desconocido de Storage";
            break;
    }

    log_error(logger, "## Query %d: FALLO DE STORAGE - %s - Causa: %s", query_id, error_desc, (tag ? tag : ""));
}