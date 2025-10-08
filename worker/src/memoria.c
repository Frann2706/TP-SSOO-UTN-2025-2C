#include "memoria.h"
#include <stdlib.h>
#include <string.h>
#include <commons/string.h>
#include <commons/bitarray.h> 
#include <commons/collections/dictionary.h>
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>
#include <commons/config.h>
#include <commons/temporal.h>
#include <sys/time.h>



// VARIABLES GLOBALES

void* memoria_interna = NULL;
t_bitarray* bitmap_marcos = NULL;
int cant_marcos = 0;
int tam_marco = 0;
t_dictionary* tablas_paginas = NULL;
extern char* ip_storage;
extern int puerto_storage;
extern char* algoritmo;
extern t_log* logger;
extern int socket_storage;

// Variables para algoritmos
static int puntero_clock = 0;
t_pagina** tabla_marcos = NULL;


// FUNCIONES

// MANEJO DE TIEMPO PARA LRU // 
int64_t obtener_timestamp_ms() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    // Convierte segundos a milisegundos y suma los microsegundos convertidos a milisegundos
    return ((int64_t)tv.tv_sec * 1000) + (tv.tv_usec / 1000); 
}

void inicializar_memoria(int tam_memoria, int block_size, t_log* logger) {
    tam_marco = block_size;
    cant_marcos = tam_memoria / block_size;

    memoria_interna = malloc(tam_memoria);
    
    int bytes_bitmap = (cant_marcos + 7) / 8;   
    void* bitarray_mem = calloc(bytes_bitmap, 1);
    bitmap_marcos = bitarray_create_with_mode(bitarray_mem, bytes_bitmap, LSB_FIRST);

    tablas_paginas = dictionary_create();
    tabla_marcos = calloc(cant_marcos, sizeof(t_pagina*));

    log_info(logger, "Memoria inicializada: %d bytes, %d marcos de %d bytes", tam_memoria, cant_marcos, tam_marco);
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
        tabla_marcos[nro_marco] = NULL;
          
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
        return NULL;
    }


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
    pagina->ultima_ref = obtener_timestamp_ms();
    tabla_marcos[marco] = pagina;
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
        pagina->ultima_ref = obtener_timestamp_ms();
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

// Esxcritura en memoria //

void escribir_bytes(char* file, char* tag, int direccion_logica, void* buffer, int tamanio, t_log* logger) {
    int bytes_escritos = 0;

    while (bytes_escritos < tamanio) {
        int nro_pagina = direccion_logica / tam_marco;
        int desplazamiento = direccion_logica % tam_marco;

        // Traigo o pido la página a Storage si no está
        t_pagina* pagina = obtener_pagina(file, tag, nro_pagina);
        if (!pagina) {
            log_error(logger, "No se pudo obtener la página %d de %s:%s", nro_pagina, file, tag);
            return;
        }

        // Calcular cuánto escribir en esta página
        int espacio_pagina = tam_marco - desplazamiento;
        int bytes_a_escribir = (tamanio - bytes_escritos < espacio_pagina) ? (tamanio - bytes_escritos) : espacio_pagina;

        // Copiar al marco real en memoria principal
        void* destino = direccion_marco(pagina->marco) + desplazamiento;
        memcpy(destino, buffer + bytes_escritos, bytes_a_escribir);

        // Marcar como modificada
        pagina->modificada = true;
        pagina->uso = true;
        pagina->ultima_ref = obtener_timestamp_ms();

        log_info(logger, "WRITE %s:%s - Página %d (Marco %d) - Offset %d - %d bytes escritos",
                 file, tag, nro_pagina, pagina->marco, desplazamiento, bytes_a_escribir);

        // Avanzar
        bytes_escritos += bytes_a_escribir;
        direccion_logica += bytes_a_escribir;
    }
}



// POR IMPLEMENTAR // 

int reemplazar_pagina(void) {
    if (strcmp(algoritmo, "LRU") == 0) {
        return reemplazo_LRU();
    } else if (strcmp(algoritmo, "CLOCK-M") == 0) {
        return reemplazo_CLOCKM();
    } else {
        log_error(logger, "Algoritmo de reemplazo desconocido: %s", algoritmo);
        return -1;
    }
}


// ------------ALGORITMO LRU -------------------
int reemplazo_LRU(void) {
    t_pagina* victima = NULL;
    int marco_victima = -1;

    // Iteramos solo sobre los marcos ocupados (1 a cant_marcos)
    for (int i = 0; i < cant_marcos; i++) {
        t_pagina* pag = tabla_marcos[i]; // Acceso directo a la página en el marco

        if (pag != NULL && pag->presente) { // Doble check de seguridad
            if (!victima || pag->ultima_ref < victima->ultima_ref) {
                victima = pag;
                marco_victima = i; // Guardamos el número de marco
            }
        }
    }

    if (!victima) return -1; // No debería pasar si hay que reemplazar

    // Si está modificada -> Write-Back (tu código actual)
    if (victima->modificada) {
        escribir_pagina_en_storage(victima);
        victima->modificada = false;
    }

    // El marco a retornar es el que ya encontramos
    int marco = victima->marco; // o marco_victima

    // Marcar como no presente y liberar en el bitmap/tabla_marcos
    victima->presente = false;
    victima->marco = -1;
    victima->uso = false; // Se limpia el bit de uso también

    marcar_marco(marco, false); // Limpia el bitarray y pone tabla_marcos[marco] = NULL

    return marco;
}

// ------------ALGORITMO CLOCK-M -------------------
int reemplazo_CLOCKM(void) {
    t_pagina* victima = NULL;

    for (int ciclo = 0; ciclo < 4; ciclo++) {
        for (int i = 0; i < cant_marcos; i++) {
            // Mueve el puntero y lo hace circular
            int marco_actual = (puntero_clock + i) % cant_marcos;
            t_pagina* pag = tabla_marcos[marco_actual];

            if (pag == NULL || !pag->presente) {
                continue; // Saltar marcos libres
            }
            
            // bit uso modif
            bool U = pag->uso;
            bool M = pag->modificada;

            if (ciclo < 2) { // Pasadas 0 y 1
                
                // Si encontramos (0, X)
                if (!U) {
                    if (!M) { // Caso 1: U=0, M=0
                        victima = pag;
                        puntero_clock = (marco_actual + 1) % cant_marcos; // Avanza el puntero
                        goto reemplazar; 
                    } else { // Caso 2: U=0, M=1
                        if (ciclo == 1) {
                            victima = pag;
                            puntero_clock = (marco_actual + 1) % cant_marcos;
                            goto reemplazar;
                        }
                    }
                }
                
                // Si encontramos U=1, en el ciclo 1 (segunda pasada), limpiamos U.
                if (U && ciclo == 1) {
                    pag->uso = false;
                }
            } else { 
            }
        }
    }

reemplazar:; // nombre para salir del bucle
    if (!victima) {
        // Si no encuentra victima en todo el ciclo hay algun error
        return -1;
    }

    int marco = victima->marco;

    // Si está modificada escribo 
    if (victima->modificada) {
        escribir_pagina_en_storage(victima);
        victima->modificada = false;
    }

    // Limpieza de metadata
    victima->presente = false;
    victima->marco = -1;
    victima->uso = false;
    
    // Limpieza del marco físico
    marcar_marco(marco, false); // Limpia bitarray y tabla_marcos[marco] = NULL

    return marco;
}

void escribir_pagina_en_storage(t_pagina* pagina) {
    // 1. Conexión
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_WRITE_PAGINA;
    crear_buffer(paquete); 

    // 3. Carga de datos al buffer
    
    cargar_string_buffer(paquete->buffer, pagina->file);
    cargar_string_buffer(paquete->buffer, pagina->tag);
    cargar_int_buffer(paquete->buffer, pagina->nro_pagina);

    // Obtener la dirección y los bytes a enviar
    void* dir = direccion_marco(pagina->marco);
   
    agregar_a_paquete(paquete, dir, tam_marco);

    // 4. Envío y Liberación de Recursos
    enviar_paquete(paquete, socket_storage);
    
    eliminar_paquete(paquete);
}

// Algoritmos de Clock-M y LRU implementados el cuatri pasado (hay que adaptarlos para que sirvan aca )
/*
if (strcmp(algoritmo_cache, "CLOCK-M") == 0) {
        int vueltas = 0;

        while (1) {
            // PRIMERA VUELTA: uso = 0, modificado = 0
            for (int i = 0; i < size; i++) {
                t_entrada_cache* e = list_get(cache, puntero_clock);

                log_debug(logger, "[CACHE] CLOCK-M [1° Vuelta]: Revisando entrada %d → PID=%d, Página=%d, Uso=%d, Modificado=%d",
                         puntero_clock, e->pid, e->pagina, e->uso, e->modificado);

                if (!e->uso && !e->modificado) {
                    log_debug(logger, "[CACHE] CLOCK-M: Reemplazando entrada (0,0) en posición %d → PID=%d, Página=%d",
                             puntero_clock, e->pid, e->pagina);
                    int victima = puntero_clock;
                    puntero_clock = (puntero_clock + 1) % size;
                    return victima;
                }

                puntero_clock = (puntero_clock + 1) % size;
            }

            // SEGUNDA VUELTA: uso = 0, modificado = 1
            for (int i = 0; i < size; i++) {
                t_entrada_cache* e = list_get(cache, puntero_clock);

                log_debug(logger, "[CACHE] CLOCK-M [2° Vuelta]: Revisando entrada %d → PID=%d, Página=%d, Uso=%d, Modificado=%d",
                         puntero_clock, e->pid, e->pagina, e->uso, e->modificado);

                if (!e->uso && e->modificado) {
                    log_debug(logger, "[CACHE] CLOCK-M: Reemplazando entrada (0,1) en posición %d → PID=%d, Página=%d",
                             puntero_clock, e->pid, e->pagina);
                    int victima = puntero_clock;
                    puntero_clock = (puntero_clock + 1) % size;
                    return victima;
                }

                if (e->uso) {
                    e->uso = false;
                    log_debug(logger, "[CACHE] CLOCK-M: Bajando bit de uso en entrada %d (PID=%d, Página=%d)",
                             puntero_clock, e->pid, e->pagina);
                }

                puntero_clock = (puntero_clock + 1) % size;
            }

            vueltas++;
            if (vueltas > 10) {
                log_warning(logger, "[CACHE] CLOCK-M: No se encontró víctima en 10 vueltas. Forzando reemplazo en posición actual.");
                return puntero_clock;
            }
        }
    }


int indice_reemplazo = 0;
        if (strcmp(algoritmo, "LRU") == 0) {
            int min_ts = ((t_entrada_tlb*)list_get(tlb, 0))->timestamp;
            for (int i = 1; i < list_size(tlb); i++) {
                t_entrada_tlb* e = list_get(tlb, i);
                if (e->timestamp < min_ts) {
                    min_ts = e->timestamp;
                    indice_reemplazo = i;
                }
            }


*/