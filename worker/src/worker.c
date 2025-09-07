#include "worker.h"
#include <op_code.h>
#include <protocolo.h>
#include <commons/log.h>
#include <socket_utils.h>
#include <pthread.h>
#include <semaphore.h>
#include <commons/collections/dictionary.h>
#include <commons/collections/list.h>

extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;

extern t_dictionary* dic_query_data;


pthread_mutex_t mutex_query_data = PTHREAD_MUTEX_INITIALIZER;

void handshake_worker_storage(t_log* logger){
    int cod_op;
    cod_op = HANDSHAKE_STORAGE;
    send(socket_storage, &cod_op, sizeof(int),0);

    cod_op = recibir_operacion(socket_storage, logger);
    if (cod_op != HANDSHAKE_WORKER){
        log_error(logger, "No recibí handshake de Storage");
        exit(EXIT_FAILURE);
    }

    t_list* lista = recibir_paquete(socket_storage);
    int* bloque = list_get(lista, 0);
    block_size = *bloque;
    
    free(bloque);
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
    aux_query.path_query = list_get(query_control, 1);
    int* aux_pc = list_get(query_control, 2);
    aux_query.qid = *aux_qid;
    aux_query.pc = *aux_pc;

    free(aux_qid);
    free(aux_pc);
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
        // Limpia \n/\r y espacios a la derecha (commons/string.h)
        string_trim_right(&linea);
        if (linea[0] == '\0') continue;   // por las dudas, evitamos vacías
        // ¡AHORA SÍ la guardamos SIEMPRE, incluso si es "END"!
        list_add(instrucciones, strdup(linea));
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


int ejecutar_instruccion(char* linea, t_log* logger) {
    if (!linea || !*linea) return -1;


    // Caso END (lo queremos reconocer tal cual lo pediste)
    if (string_equals_ignore_case(work, "END")) {
        int rc = ejecutar_end(logger);
        free(work);
        return (rc == 0) ? 1 : -1;  // 1 = fin del script
    }

    // WRITE necesita "el resto" como data -> n_split en 4 partes:
    // WRITE <tag> <offset> <data...>
    if (string_starts_with(work, "WRITE ") || string_starts_with(work, "write ")) {
        char** p = string_n_split(work, 4, " ");
        if (!p || !p[1] || !p[2] || !p[3]) { 
            string_array_destroy(p); 
            free(work); 
            return -1; 
        }

        const char* tag   = p[1];
        int         off   = atoi(p[2]);
        const char* data  = p[3];   // resto de la línea (puede tener espacios)

        int rc = ejecutar_write(tag, off, data, logger);
        string_array_destroy(p);
        free(work);
        return (rc == 0) ? 0 : -1;
    }

    // Resto de instrucciones: split "normal" por espacios
    char** t = string_split(work, " ");
    if (!t || !t[0]) { string_array_destroy(t); free(work); return -1; }

    int rc = 0;

    if (string_equals_ignore_case(t[0], "CREATE")) {
        if (!t[1]) rc = -1;
        else rc = ejecutar_create(t[1], logger);
    }
    else if (string_equals_ignore_case(t[0], "TRUNCATE")) {
        if (!t[1] || !t[2]) rc = -1;
        else rc = ejecutar_truncate(t[1], atoi(t[2]), logger);
    }
    else if (string_equals_ignore_case(t[0], "FLUSH")) {
        // soporta "FLUSH" y "FLUSH <tag>"
        const char* opt_tag = t[1] ? t[1] : NULL;
        rc = ejecutar_flush(opt_tag, logger);
    }
    else if (string_equals_ignore_case(t[0], "COMMIT")) {
        if (!t[1]) rc = -1;
        else rc = ejecutar_commit(t[1], logger);
    }
    else if (string_equals_ignore_case(t[0], "READ")) {
        if (!t[1] || !t[2] || !t[3]) rc = -1;
        else rc = ejecutar_read(t[1], atoi(t[2]), atoi(t[3]), logger);
    }
    else if (string_equals_ignore_case(t[0], "TAG")) {
        if (!t[1] || !t[2]) rc = -1;
        else rc = ejecutar_tag(t[1], t[2], logger);
    }
    else if (string_equals_ignore_case(t[0], "DELETE")) {
        if (!t[1]) rc = -1;
        else rc = ejecutar_delete(t[1], logger);
    }
    else {
        log_error(logger, "Instrucción desconocida: %s", t[0]);
        rc = -1;
    }

    string_array_destroy(t);
    free(work);
    return (rc == 0) ? 0 : -1;
}