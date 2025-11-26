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

extern t_dictionary* dic_query_data;

pthread_mutex_t mutex_query_data = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_query = PTHREAD_MUTEX_INITIALIZER;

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

    char* key = string_itoa(qid);

    pthread_mutex_lock(&mutex_query_data);

    if (dictionary_has_key(dic_query_data, key)) {
        t_query_data* st = dictionary_get(dic_query_data, key);
        // Si por algún motivo el mismo QID viene con otro path, recargar (edge case)
        if (strcmp(st->path, path_script) != 0) {
            // Reemplazo limpio
            dictionary_remove(dic_query_data, key); // no libera
            free_query_data(st);

            t_query_data* nuevo = malloc(sizeof(t_query_data));
            nuevo->qid = qid;
            nuevo->path = strdup(path_script);
            nuevo->instrucciones = cargar_instrucciones(path_script, logger);

            if (!nuevo->instrucciones) { 
                free(nuevo->path); 
                free(nuevo); 
                free(key); 
                pthread_mutex_unlock(&mutex_query_data); 
                return NULL; 
            }
            
            dictionary_put(dic_query_data, key, nuevo);
            
            pthread_mutex_unlock(&mutex_query_data);
            return nuevo;
        }
        free(key);
        pthread_mutex_unlock(&mutex_query_data);
        return st; // ya estaba
    }

    // No existe: cargar del disco y guardar
    t_query_data* nuevo = malloc(sizeof(t_query_data));
    nuevo->qid = qid;
    nuevo->path = strdup(path_script);
    nuevo->instrucciones = cargar_instrucciones(path_script, logger);

    if (!nuevo->instrucciones) { 
        free(nuevo->path); 
        free(nuevo); 
        free(key); 
        pthread_mutex_unlock(&mutex_query_data); 
        return NULL; 
    }

    dictionary_put(dic_query_data, key, nuevo); // el diccionario se queda con 'key'
    pthread_mutex_unlock(&mutex_query_data);
    return nuevo;
}

int ejecutar_instruccion(int query_id, char* linea_original, t_log* logger, int pc) {
    // ================== 0) Validación y copia de trabajo ==================
    if (linea_original == NULL) return -1;

    // Duplico la línea porque la voy a modificar (poner '\0' para cortar tokens)
    char* linea_trabajo = strdup(linea_original);
    if (!linea_trabajo) return -1;

    // Le saco espacios/saltos de línea sobrantes de ambos lados
    string_trim(&linea_trabajo);
    if (linea_trabajo[0] == '\0') { 
        free(linea_trabajo); 
        return 0; // línea vacía => no hace nada
    }

    // Voy a ir avanzando con un cursor por la misma cadena
    char* cursor = linea_trabajo;

    // ================== 1) Tomar OPCODE (primer token hasta el primer espacio) ==================
    // Saltear espacios iniciales (por si quedó alguno)
    while (*cursor == ' ' || *cursor == '\t') cursor++;

    // Inicio del opcode
    char* inicio_opcode = cursor;

    // Avanzo hasta espacio o fin de línea
    while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;

    // Ahora cursor está parado en espacio o fin. Corto el opcode poniendo '\0'
    char caracter_guardado = *cursor;
    *cursor = '\0';
    char* opcode = inicio_opcode;

    // Si había un espacio, avanzo el cursor para que quede en el próximo token
    if (caracter_guardado != '\0') cursor++;

    // ================== 2) RAMAS POR OPCODE ==================
    // Nota: para comparar ignorando mayúsculas, uso string_equals_ignore_case(op1, op2).

    // ---------- END (sin argumentos) ----------
    if (string_equals_ignore_case(opcode, "END")) {

        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // Si hay algo más que basura, igual lo ignoramos; el enunciado marca que termina.
        free(linea_trabajo);
        return 1; // fin de script
    }

    // ---------- CREATE <FILE:TAG> ----------
    if (string_equals_ignore_case(opcode, "CREATE")) {

        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // Tomo el siguiente token como FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }

        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin = *cursor;
        *cursor = '\0'; // token listo en inicio_filetag

        // PARTO FILE:TAG sin usar char**: busco el ':'
        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo);
            return -1; // formato inválido
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // TODO: acá llamá a tu Storage para crear el tag
        storage_create(nombre_archivo, nombre_tag, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- TRUNCATE <FILE:TAG> <TAM> ----------
    if (string_equals_ignore_case(opcode, "TRUNCATE")) {

        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // 1er arg: FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        if (guarda_fin1 != '\0') cursor++; // paso al posible 2do arg

        // 2do arg: TAM (entero)
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_tam = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin2 = *cursor; *cursor = '\0';

        // validar entero (solo dígitos con opcional +/-)
        char* puntero_num = inicio_tam;
        if (*puntero_num == '+' || *puntero_num == '-') puntero_num++;
        if (*puntero_num == '\0') { free(linea_trabajo); return -1; }
        for (char* c = puntero_num; *c; c++) if (!isdigit((unsigned char)*c)) { free(linea_trabajo); return -1; }
        int nuevo_tamanio = atoi(inicio_tam);

        // Si tu consigna exige múltiplo de block_size, validalo acá:
        // if (block_size > 0 && (nuevo_tamanio % block_size) != 0) { free(linea_trabajo); return -1; }

        storage_truncate(nombre_archivo, nombre_tag, nuevo_tamanio, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- WRITE <FILE:TAG> <BASE> <CONTENIDO...> ----------
    if (string_equals_ignore_case(opcode, "WRITE")) {

        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);

        // FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        if (guarda_fin1 != '\0') cursor++;

        // BASE (entero)
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_base = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin2 = *cursor; *cursor = '\0';

        char* puntero_num = inicio_base;
        if (*puntero_num == '+' || *puntero_num == '-') puntero_num++;
        if (*puntero_num == '\0') { free(linea_trabajo); return -1; }
        for (char* c = puntero_num; *c; c++) if (!isdigit((unsigned char)*c)) { free(linea_trabajo); return -1; }
        int base_direccion = atoi(inicio_base);

        if (guarda_fin2 != '\0') cursor++;

        // CONTENIDO (todo el resto de la línea, permitiendo espacios)
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* contenido = cursor;

        // "rtrim" a mano: le saco espacios/saltos al final del contenido
        size_t largo_contenido = strlen(contenido);
        while (largo_contenido > 0) {
            char ultimo = contenido[largo_contenido - 1];
            if (ultimo == ' ' || ultimo == '\t' || ultimo == '\n' || ultimo == '\r')
                contenido[--largo_contenido] = '\0';
            else break;
        }
        if (contenido[0] == '\0') { free(linea_trabajo); return -1; }

        // TODO: MMU + escritura (y retardo por cada página tocada)
        memoria_write(nombre_archivo, nombre_tag, base_direccion, contenido, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        free(linea_trabajo);
        return 0;
    }

    // ---------- READ <FILE:TAG> <BASE> <TAM> ----------
    if (string_equals_ignore_case(opcode, "READ")) {
        
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        if (guarda_fin1 != '\0') cursor++;

        // BASE
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_base = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin2 = *cursor; *cursor = '\0';

        char* puntero_num_base = inicio_base;
        if (*puntero_num_base == '+' || *puntero_num_base == '-') puntero_num_base++;
        if (*puntero_num_base == '\0') { free(linea_trabajo); return -1; }
        for (char* c = puntero_num_base; *c; c++) if (!isdigit((unsigned char)*c)) { free(linea_trabajo); return -1; }
        int base_direccion = atoi(inicio_base);

        if (guarda_fin2 != '\0') cursor++;

        // TAM
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_tam = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin3 = *cursor; *cursor = '\0';

        char* puntero_num_tam = inicio_tam;
        if (*puntero_num_tam == '+' || *puntero_num_tam == '-') puntero_num_tam++;
        if (*puntero_num_tam == '\0') { free(linea_trabajo); return -1; }
        for (char* c = puntero_num_tam; *c; c++) if (!isdigit((unsigned char)*c)) { free(linea_trabajo); return -1; }
        int tamanio_lectura = atoi(inicio_tam);

        // TODO: MMU + lectura (y retardo por cada página tocada)
        char* buffer_leido = NULL;
        memoria_read(nombre_archivo, nombre_tag, base_direccion, tamanio_lectura, query_id, &buffer_leido);
        // enviar buffer_leido al Master si corresponde
        free(buffer_leido);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        (void)guarda_fin3;
        free(linea_trabajo);
        return 0;
    }

    // ---------- TAG <SRC_FILE:TAG> <DST_FILE:TAG> ----------
    if (string_equals_ignore_case(opcode, "TAG")) {
        
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // SRC - ORIGEN
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_src = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* c1 = strchr(inicio_src, ':');
        if (!c1 || c1 == inicio_src || *(c1 + 1) == '\0') { free(linea_trabajo); return -1; }
        *c1 = '\0';
        char* archivo_origen = inicio_src;
        char* tag_origen  = c1 + 1;

        if (guarda_fin1 != '\0') cursor++;

        // DST - DESTINO
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_dst = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin2 = *cursor; *cursor = '\0';

        char* c2 = strchr(inicio_dst, ':');
        if (!c2 || c2 == inicio_dst || *(c2 + 1) == '\0') { free(linea_trabajo); return -1; }
        *c2 = '\0';
        char* archivo_destino = inicio_dst;
        char* tag_destino  = c2 + 1;

        storage_tag(archivo_origen, tag_origen, archivo_destino, tag_destino, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        (void)guarda_fin2;
        free(linea_trabajo);
        return 0;
    }

    // ---------- COMMIT <FILE:TAG> ----------
    if (string_equals_ignore_case(opcode, "COMMIT")) {
        
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        // TODO: FLUSH implícito y luego commit en Storage
        // memoria_flush(nombre_archivo, nombre_tag, query_id);
        storage_commit(nombre_archivo, nombre_tag, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        (void)guarda_fin1;
        free(linea_trabajo);
        return 0;
    }

    // ---------- FLUSH <FILE:TAG> ----------
    if (string_equals_ignore_case(opcode, "FLUSH")) {
        
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        memoria_flush(nombre_archivo, nombre_tag, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        (void)guarda_fin1;
        free(linea_trabajo);
        return 0;
    }

    // ---------- DELETE <FILE:TAG> ----------
    if (string_equals_ignore_case(opcode, "DELETE")) {
        
        log_info(logger, "## Query %d: FETCH - Program Counter: %d - %s", query_id, pc, opcode);
        
        // FILE:TAG
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (*cursor == '\0') { free(linea_trabajo); return -1; }
        char* inicio_filetag = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') cursor++;
        char guarda_fin1 = *cursor; *cursor = '\0';

        char* posicion_dos_puntos = strchr(inicio_filetag, ':');
        if (!posicion_dos_puntos || posicion_dos_puntos == inicio_filetag || *(posicion_dos_puntos + 1) == '\0') {
            free(linea_trabajo); return -1;
        }
        *posicion_dos_puntos = '\0';
        char* nombre_archivo = inicio_filetag;
        char* nombre_tag     = posicion_dos_puntos + 1;

        storage_delete(nombre_archivo, nombre_tag, query_id);

        log_info(logger, "## Query %d: - Instrucción realizada: %s", query_id, opcode);
        (void)guarda_fin1;
        free(linea_trabajo);
        return 0;
    }

    // ---------- Si no matcheó ningún opcode ----------
    free(linea_trabajo);
    return -1;
}

// ======= ESTAS SON TODAS LAS INSTRUCCION Q HAY + ACLARACION DE A QUIEN AFECTA (memoria interna/storage) =======
//Create terminado
void storage_create(char* nombre_archivo, char* nombre_tag, int query_id){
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
        exit(EXIT_FAILURE); // Detiene el worker porque la función es void y no puede reportar fallo al interprete
    }
}

//Truncate terminado
void storage_truncate(char* nombre_archivo, char* nombre_tag, int nuevo_tamanio, int query_id){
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
        exit(EXIT_FAILURE);
    } else {
        log_info(logger, "## Query %d: TRUNCATE %s:%s OK", query_id, nombre_archivo, nombre_tag);
    }
}

void memoria_write(char* nombre_archivo, char* nombre_tag, int base_direccion, char* contenido, int query_id){
    int tamanio = (int)strlen(contenido);
    log_info(logger, "el query %d escribó ", query_id);
    escribir_bytes(nombre_archivo, nombre_tag, base_direccion, (void*)contenido, tamanio, logger, query_id);
}

void memoria_read(char* nombre_archivo, char* nombre_tag, int base_direccion, int tamanio_lectura, int query_id, char* buffer_leido){
    (void)buffer_leido; // no lo usamos en la variante que responde al Master
    if (tamanio_lectura <= 0) return;
    log_info(logger, "el query %d leyó ", query_id);
    leer_bytes_y_enviar(nombre_archivo, nombre_tag, base_direccion, tamanio_lectura, socket_master, logger, query_id);
}

//Tag terminado
void storage_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, int query_id){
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
        exit(EXIT_FAILURE);
    }
}

void storage_commit(char* nombre_archivo, char* nombre_tag, int query_id){
    
    memoria_flush(nombre_archivo, nombre_tag, query_id);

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
        exit(EXIT_FAILURE);
    }
    log_info(logger, "## %d - Commit de File:Tag %s:%s OK", query_id, nombre_archivo, nombre_tag);
}

// --- helper: flush de una lista (un solo File:Tag) ---
void flush_lista_paginas(t_list* lista, int qid) {
    if (!lista) return;

    for (int i = 0; i < list_size(lista); i++) {
        t_pagina* pag = list_get(lista, i);
        if (!pag) continue;

        if (pag->presente && pag->modificada) {
            // costo de acceso a memoria interna antes del write-back
            usleep(retardo_memoria * 1000);
            escribir_pagina_en_storage(pag, qid);
            pag->modificada = false;

            log_info(logger, "## Query %d: FLUSH - %s:%s - Página %d (Marco %d) persistida", qid, pag->file, pag->tag, pag->nro_pagina, pag->marco);
        }
    }
}

// --- FLUSH de un File:Tag ---
void memoria_flush(char* nombre_archivo, char* nombre_tag, int query_id) {
    if (!nombre_archivo || !nombre_tag) return;

    char* key = string_from_format("%s:%s", nombre_archivo, nombre_tag);

    pthread_mutex_lock(&mutex_tablas_paginas);
    t_list* lista = dictionary_get(tablas_paginas, key);
    pthread_mutex_unlock(&mutex_tablas_paginas);

    if (lista) flush_lista_paginas(lista, query_id);
    free(key);
}

// --- FLUSH de TODO lo sucio (todas las entradas del diccionario) ---
void memoria_flush_todos(int query_id) {
    // 1) sacar snapshot de las keys sin mantener el lock
    pthread_mutex_lock(&mutex_tablas_paginas);
    t_list* keys = dictionary_keys(tablas_paginas); // lista de char* (copias)
    pthread_mutex_unlock(&mutex_tablas_paginas);

    if (!keys) return;

    // 2) recorrer keys y flushear cada lista
    for (int i = 0; i < list_size(keys); i++) {
        char* key = list_get(keys, i);

        pthread_mutex_lock(&mutex_tablas_paginas);
        t_list* lista = dictionary_get(tablas_paginas, key);
        pthread_mutex_unlock(&mutex_tablas_paginas);

        if (lista) flush_lista_paginas(lista, query_id);
    }

    // 3) liberar snapshot de keys
    list_destroy_and_destroy_elements(keys, free);
}

//Delete terminado
void storage_delete(char* nombre_archivo, char* nombre_tag, int query_id){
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
        exit(EXIT_FAILURE);
    }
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