#include "memoria.h"
#include <stdlib.h>
#include <string.h>
#include <commons/string.h>
#include <commons/bitarray.h> 


// VARIABLES GLOBALES

void* memoria_interna = NULL;
t_bitarray* bitmap_marcos = NULL;
int cant_marcos = 0;
int tam_marco = 0;
t_dictionary* tablas_paginas = NULL;


// FUNCIONES

void inicializar_memoria(int tam_memoria, int block_size, t_log* logger) {
    tam_marco = block_size;
    cant_marcos = tam_memoria / block_size;

    memoria_interna = malloc(tam_memoria);
    bitmap_marcos = calloc(cant_marcos, sizeof(uint8_t)); // arranca todo en 0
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
    return memoria_interna + (nro_marco * tam_marco);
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

void liberar_tabla_paginas(void* tablas_paginas) {
    list_destroy_and_destroy_elements((t_list*)tablas_paginas, free);
}

void liberar_memoria(void) {
    free(memoria_interna);
    bitarray_destroy(bitmap_marcos);
    dictionary_destroy_and_destroy_elements(tablas_paginas, (void*)liberar_tabla_paginas);
}
