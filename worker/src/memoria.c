#include "memoria.h"
#include <stdlib.h>
#include <string.h>
#include <commons/string.h>
#include <commons/bitarray.h> 
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>
#include <commons/config.h>


// VARIABLES GLOBALES

void* memoria_interna = NULL;
t_bitarray* bitmap_marcos = NULL;
int cant_marcos = 0;
int tam_marco = 0;
t_dictionary* tablas_paginas = NULL;
char* STORAGE_IP;
int STORAGE_PUERTO;


// FUNCIONES

// LEER CONFIG MEMORIA


void cargar_configuracion() {
    t_config* config = config_create("memoria.config");
    STORAGE_IP = strdup(config_get_string_value(config, "STORAGE_IP"));
    STORAGE_PUERTO = config_get_int_value(config, "STORAGE_PUERTO");
    config_destroy(config);
}


void inicializar_memoria(int tam_memoria, int block_size, t_log* logger) {
    tam_marco = block_size;
    cant_marcos = tam_memoria / block_size;

    memoria_interna = malloc(tam_memoria);
    
    int bytes_bitmap = (cant_marcos + 7) / 8;   
    void* bitarray_mem = calloc(bytes_bitmap, 1);
    bitmap_marcos = bitarray_create_with_mode(bitarray_mem, bytes_bitmap, LSB_FIRST);


    tablas_paginas = dictionary_create();

    log_info(logger, "Memoria inicializada: %d bytes, %d marcos de %d bytes",
             tam_memoria, cant_marcos, tam_marco);
}

int obtener_marco_libre() {
    for (int i = 0; i < cant_marcos; i++) {
        if (!bitarray_test_bit(bitmap_marcos, i)) {
            return i;
        }
    }
    return -1; // sin marcos libres
}

void marcar_marco(int nro_marco, bool ocupado) {
    if (nro_marco < 0 || nro_marco >= cant_marcos) return;
        if (ocupado) {
        bitarray_set_bit(bitmap_marcos, nro_marco); // Marcar como 1 (ocupado)
    } else {
        bitarray_clean_bit(bitmap_marcos, nro_marco); // Marcar como 0 (libre)
    }
}

void* direccion_marco(int nro_marco) {
    if (nro_marco < 0 || nro_marco >= cant_marcos) return NULL;
    return (char*)memoria_interna + (nro_marco * tam_marco);
}

t_pagina* buscar_pagina(char* file, char* tag, int nro_pagina) {
    char* key = string_from_format("%s:%s", file, tag);
    t_list* lista = dictionary_get(tablas_paginas, key);
    free(key);

    if (lista == NULL) return NULL;

    for (int i = 0; i < list_size(lista); i++) {
        t_pagina* pag = list_get(lista, i);
        if (pag->nro_pagina == nro_pagina) return pag;
    }
    return NULL;
}

t_pagina* crear_pagina(char* file, char* tag, int nro_pagina) {
    t_pagina* pag = malloc(sizeof(t_pagina));
    pag->file = strdup(file);
    pag->tag = strdup(tag);
    pag->nro_pagina = nro_pagina;
    pag->marco = -1;
    pag->presente = false;
    pag->modificada = false;
    pag->uso = false;
    pag->ultima_ref = 0;

    char* key = string_from_format("%s:%s", file, tag);

    if (!dictionary_has_key(tablas_paginas, key)) {
        dictionary_put(tablas_paginas, key, list_create());
    }

    t_list* lista = dictionary_get(tablas_paginas, key);
    list_add(lista, pag);

    free(key);
    return pag;
}

void destruir_pagina(void* elem) {
    t_pagina* pag = (t_pagina*)elem;
    free(pag->file);
    free(pag->tag);
    free(pag);
}

void liberar_tabla_paginas(void* tabla) {
    list_destroy_and_destroy_elements((t_list*)tabla, destruir_pagina);
}


void liberar_memoria(void) {
    free(memoria_interna);
    bitarray_destroy(bitmap_marcos);
    dictionary_destroy_and_destroy_elements(tablas_paginas, (void*)liberar_tabla_paginas);
}


// Por revisar //

//Busca una pagina en memoria y si no esta la pide en storage
// En caso de no haber lugar ejecuta reemplzar pagina

t_pagina* obtener_pagina(char* file, char* tag, int nro_pagina) {
    t_pagina* pagina = buscar_pagina(file, tag, nro_pagina);

    if (pagina && pagina->presente) {
        // Página ya está en memoria
        return pagina;
    }

    // No está → solicitar a Storage
    // ----------------------------------
    int socket_storage = crear_conexion(STORAGE_IP, STORAGE_PUERTO);
    if (socket_storage < 0) {
        return NULL;
    }

    // Crear paquete READ página
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_PEDIR_PAGINA; // definir en op_code.h
    crear_buffer(paquete);

    cargar_string_buffer(paquete->buffer, file);
    cargar_string_buffer(paquete->buffer, tag);
    cargar_int_buffer(paquete->buffer, nro_pagina);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    // Recibir datos
    int size;
    void* datos = recibir_buffer(&size, socket_storage);
    if (!datos || size <= 0) {
        close(socket_storage);
        return NULL;
    }

    close(socket_storage);

    // Crear página si no existe
    if (!pagina) {
        pagina = crear_pagina(file, tag, nro_pagina);
    }

    // Buscar marco libre
    int marco = obtener_marco_libre();
    if (marco == -1) {
        marco = reemplazar_pagina(); // FAALTA IMPLEMENTAR
    }

    if (marco == -1) {
        free(datos);
        return NULL; // No hay marco disponible
    }

    // Copiar datos en memoria 
    void* dir = direccion_marco(marco);
    memcpy(dir, datos, size);

    // Actualizar página
    pagina->marco = marco;
    pagina->presente = true;
    pagina->modificada = false;
    pagina->uso = true;
    pagina->ultima_ref = temporal_gettime();

    marcar_marco(marco, true);

    free(datos);
    
    return pagina;
}


// LEctura completa y enviar resultados 

void leer_bytes_y_enviar(char* file, char* tag, int dir_base, int tamanio, int socket_master, t_log* logger) {
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_READ; 
    crear_buffer(paquete);

    int bytes_leidos = 0;

    while (bytes_leidos < tamanio) {
        int dir_actual = dir_base + bytes_leidos;

        int nro_pagina = dir_actual / tam_marco;
        int offset = dir_actual % tam_marco;

        // Traer página, pedir a Storage si no está presente
        t_pagina* pagina = obtener_pagina(file, tag, nro_pagina);
        if (!pagina) {
            log_error(logger, "No se pudo obtener página %d de %s:%s", nro_pagina, file, tag);
            eliminar_paquete(paquete);
            return;
        }

        int espacio_en_pagina = tam_marco - offset;
        int bytes_a_leer = (tamanio - bytes_leidos < espacio_en_pagina) ? (tamanio - bytes_leidos) : espacio_en_pagina;

        void* dir_marco = direccion_marco(pagina->marco);
        if (!dir_marco) {
            log_error(logger, "Error obteniendo dirección marco %d", pagina->marco);
            eliminar_paquete(paquete);
            return;
        }

        // Agregar los datos al paquete
        agregar_a_paquete(paquete, dir_marco + offset, bytes_a_leer);

        // Actualizar métricas y bits
        pagina->uso = true;
        pagina->ultima_ref = temporal_gettime();
        bytes_leidos += bytes_a_leer;
    }

    // Enviar paquete  a Master
    if (enviar_paquete(paquete, socket_master) < 0) {
        log_error(logger, "Error enviando READ al Master");
    } else {
        log_info(logger, "READ enviado correctamente: %d bytes", tamanio);
    }

    eliminar_paquete(paquete);
}


// POR IMPLEMENTAR // 

int reemplazar_pagina(void) {
    // Por ahora devolvemos un marco fijo o un marco libre de prueba
    // Implementar CLOCK-M o LRU
    return obtener_marco_libre();
}