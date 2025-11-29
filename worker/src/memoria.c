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
#include <unistd.h>



// VARIABLES GLOBALES

void* memoria_interna = NULL;
t_bitarray* bitmap_marcos = NULL;
int cant_marcos = 0;
int tam_marco = 0;
t_dictionary* tablas_paginas = NULL;
char* STORAGE_IP;
int STORAGE_PUERTO;
extern char* algoritmo;
extern int retardo_memoria;
extern t_log* logger;
extern int socket_storage;
extern int socket_master;

// Sincronizacion 
pthread_mutex_t mutex_tablas_paginas = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_marcos = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_memoria_interna = PTHREAD_MUTEX_INITIALIZER;

// Variables para algoritmos
static int puntero_clock = 0;
t_pagina** tabla_marcos = NULL;
int contador_lru = 0;


// FUNCIONES




// LEER CONFIG MEMORIA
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

    t_list* lista = dictionary_get(tablas_paginas, key);
    if (!lista) {
        // acá el diccionario se queda con `key`, NO la volvemos a free-ar
        lista = list_create();
        dictionary_put(tablas_paginas, key, lista);
    } else {
        // ya existía una key igual; la que acabamos de crear es basura, esta sí se puede liberar
        free(key);
    }

    list_add(lista, pag);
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
    pthread_mutex_destroy(&mutex_tablas_paginas);
    pthread_mutex_destroy(&mutex_marcos);
    pthread_mutex_destroy(&mutex_memoria_interna);
}


// Por revisar //

//Busca una pagina en memoria y si no esta la pide en storage
// En caso de no haber lugar ejecuta reemplzar pagina
t_pagina* obtener_pagina(char* file, char* tag, int nro_pagina, int qid, int* error_code) {
    *error_code = LISTO_OK;

    int marco_destino = -1;
    t_pagina* victima = NULL;
    
    pthread_mutex_lock(&mutex_tablas_paginas);
    t_pagina* pagina = buscar_pagina(file, tag, nro_pagina);
    pthread_mutex_unlock(&mutex_tablas_paginas);

    // Página ya está en memoria
    if (pagina && pagina->presente) {
        return pagina;
    }

    log_info(logger, "Query %d: - Memoria Miss - File: %s - Tag: %s - Pagina: %d", qid, file, tag, nro_pagina);

    // Crear paquete PEDIR PAGINA/BLOQUE
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_PEDIR_PAGINA; // definir en op_code.h
    crear_buffer(paquete);

    cargar_int_buffer(paquete->buffer, qid);
    cargar_string_buffer(paquete->buffer, file);
    cargar_string_buffer(paquete->buffer, tag);
    cargar_int_buffer(paquete->buffer, nro_pagina);

    enviar_paquete(paquete, socket_storage);
    eliminar_paquete(paquete);

    // 2) Recibir código de operación de respuesta
    int cod_op = recibir_operacion(socket_storage, logger);
    if (cod_op != LISTO_OK) {
        // Falló la lectura (ej: archivo no existe, fuera de limite)
        *error_code = cod_op;
        return NULL;
    }

    // 3) Recibir el paquete con el bloque
    t_list* valores = recibir_paquete(socket_storage);
    if (!valores || list_size(valores) < 1) {
        if (valores) list_destroy_and_destroy_elements(valores, free);
        log_error(logger, "Respuesta vacía al pedir página %d de %s:%s", nro_pagina, file, tag);
        return NULL;
    }

    // El bloque viene como ÚNICO ítem del paquete
    char* datos = (char*) list_get(valores, 0);
    int size = tam_marco;    // = block_size, por el handshake

    // ---------- A partir de acá, tu lógica de marcos tal cual ----------


    // Crear página si no existe
    if (!pagina) {
        pthread_mutex_lock(&mutex_tablas_paginas);
        pagina = crear_pagina(file, tag, nro_pagina);
        pthread_mutex_unlock(&mutex_tablas_paginas);
    }

    pthread_mutex_lock(&mutex_marcos);    
    marco_destino = obtener_marco_libre();
    if (marco_destino == -1) {
        // Es necesario reemplazar
        int marco_victima = reemplazar_pagina(); // Devuelve la victima (numero marco)
        
        if (marco_victima != -1) {
            victima = tabla_marcos[marco_victima]; 
            marco_destino = marco_victima;

            if(victima){
                log_info(logger, "## Query %d: Se reemplaza la página %s:%s/%d por la %s:%s/%d", qid, victima->file, victima->tag, victima->nro_pagina, file, tag, nro_pagina);
            }

        } else {
            // Fallo en reemplazo
            pthread_mutex_unlock(&mutex_marcos);
            list_destroy_and_destroy_elements(valores, free);
            //free(datos);
            *error_code = FIN_ERROR;
            return NULL; 
        }
    }
    
    //  WRITE-BACK
    if (victima && victima->modificada) {
        
        pthread_mutex_unlock(&mutex_marcos); // Libero marcos durante la escritura en storage
        
        int rta = escribir_pagina_en_storage(victima, qid); 

        if(rta != LISTO_OK){
            *error_code = rta;
            //free(datos);
            list_destroy_and_destroy_elements(valores, free);
            return NULL;
        }

        pthread_mutex_lock(&mutex_marcos); 
        victima->modificada = false; // Ya se escribió, limpia el bit

    } if (victima) {
        // IMPORTANTE: Aquí invalidamos la página anterior
        log_info(logger, "Query %d: Se libera el Marco: %d perteneciente al - File: %s - Tag: %s", qid, marco_destino, victima->file, victima->tag);
        victima->presente = false;  // <--- AGREGAR ESTO SI NO ESTABA
        victima->marco = -1; 
        marcar_marco(marco_destino, false); // Limpiar metadata del marco si tenés bitmap
    }

    // Copiar datos en memoria 
    void* dir = direccion_marco(marco_destino);
    pthread_mutex_lock(&mutex_memoria_interna);
    memcpy(dir, datos, size);
    //usleep(retardo_memoria * 1000);
    pthread_mutex_unlock(&mutex_memoria_interna);

    // Actualizar página
    pagina->marco = marco_destino;
    pagina->presente = true;
    pagina->modificada = false;
    pagina->uso = true;
    pagina->ultima_ref = contador_lru;
    contador_lru++;
    tabla_marcos[marco_destino] = pagina;
    marcar_marco(marco_destino, true);

    log_info(logger, "Query %d: Se asigna el Marco: %d a la Página: %d perteneciente al - File: %s - Tag: %s", qid,  marco_destino, nro_pagina, file, tag);

    // LOG: Bloque ingresado en memoria
    log_info(logger, "Query %d: - Memoria Add - File: %s - Tag: %s - Pagina: %d - Marco: %d", qid, file, tag, nro_pagina, marco_destino);

    pthread_mutex_unlock(&mutex_marcos);

    list_destroy_and_destroy_elements(valores, free);
    
    return pagina;
}


// LEctura completa y enviar resultados 
int leer_bytes_y_enviar(char* file, char* tag, int dir_base, int tamanio, int socket_master, t_log* logger, int query_id) {
    // 1. Buffer temporal para juntar todas las partes
    char* buffer_completo = malloc(tamanio);
    int bytes_leidos_total = 0;

    // --- BUCLE DE LECTURA (Solo junta datos, no toca el paquete) ---
    while (bytes_leidos_total < tamanio) {
        int dir_actual = dir_base + bytes_leidos_total;
        int nro_pagina = dir_actual / tam_marco;
        int offset = dir_actual % tam_marco;
        int error_code = LISTO_OK;

        t_pagina* pagina = obtener_pagina(file, tag, nro_pagina, query_id, &error_code);
        if (!pagina) {
            log_error(logger, "No se pudo obtener página %d", nro_pagina);
            free(buffer_completo);
            return error_code; // Manejar error acorde a tu lógica
        }

        int espacio_en_pagina = tam_marco - offset;
        int bytes_a_leer = (tamanio - bytes_leidos_total < espacio_en_pagina) ? 
                           (tamanio - bytes_leidos_total) : espacio_en_pagina;

        void* dir_marco = direccion_marco(pagina->marco);
        int direccion_fisica = pagina->marco * tam_marco + offset;
        
        // Copiamos al buffer grande
        pthread_mutex_lock(&mutex_memoria_interna); // Protegemos lectura de RAM
        memcpy(buffer_completo + bytes_leidos_total, (char*)dir_marco + offset, bytes_a_leer);
        log_info(logger, "Query %d: Acción: LEER - Dirección Física: %d - Valor: %.*s", query_id, direccion_fisica, bytes_a_leer, (char*)dir_marco + offset);
        usleep(retardo_memoria * 1000);
        pthread_mutex_unlock(&mutex_memoria_interna);

        // Actualizar metadata
        pthread_mutex_lock(&mutex_marcos);
        pagina->uso = true;
        pagina->ultima_ref = contador_lru;
        contador_lru++;
        pthread_mutex_unlock(&mutex_marcos);

        bytes_leidos_total += bytes_a_leer;
    }

    // --- ENVIO DEL PAQUETE (Una sola vez, fuera del while) ---
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_WORKER_LECTURA; 
    crear_buffer(paquete);
  
    
    // Agregamos: 1. QID, 2. TAMAÑO, 3. DATOS PUROS 4. FILE 5.
    agregar_a_paquete(paquete, &query_id, sizeof(int));
    agregar_a_paquete(paquete, &tamanio, sizeof(int));
    agregar_a_paquete(paquete, buffer_completo, tamanio); 
    cargar_string_buffer(paquete->buffer, file);
    cargar_string_buffer(paquete->buffer, tag);

    enviar_paquete(paquete, socket_master);
    eliminar_paquete(paquete);
    free(buffer_completo);
    return LISTO_OK;
}

// Escritura en memoria //
int escribir_bytes(char* file, char* tag, int direccion_logica, void* buffer, int tamanio, t_log* logger, int query_id) {
    int bytes_escritos = 0;

    while (bytes_escritos < tamanio) {
        int nro_pagina = direccion_logica / tam_marco;
        int desplazamiento = direccion_logica % tam_marco;
        int error_code = LISTO_OK;

        // Traigo o pido la página a Storage si no está
        t_pagina* pagina = obtener_pagina(file, tag, nro_pagina, query_id, &error_code);
        if (!pagina) {
            log_error(logger, "No se pudo obtener la página %d de %s:%s", nro_pagina, file, tag);
            return error_code;
        }

        // Calcular cuánto escribir en esta página
        int espacio_pagina = tam_marco - desplazamiento;
        int bytes_a_escribir = (tamanio - bytes_escritos < espacio_pagina) ? (tamanio - bytes_escritos) : espacio_pagina;

        // Copiar al marco real en memoria principal
        void* destino = (char*)direccion_marco(pagina->marco) + desplazamiento;
        int direccion_fisica = pagina->marco*tam_marco+desplazamiento;

        pthread_mutex_lock(&mutex_memoria_interna);

        memcpy(destino, (char*)buffer + bytes_escritos, bytes_a_escribir);
        log_info(logger, "Query %d: Acción: ESCRIBIR - Dirección Física: %d - Valor: %.*s", query_id, direccion_fisica, bytes_a_escribir, (char*)buffer + bytes_escritos);
        usleep(retardo_memoria * 1000);
        pthread_mutex_unlock(&mutex_memoria_interna);

        // Marcar como modificada
        pthread_mutex_lock(&mutex_marcos);
        pagina->modificada = true;
        pagina->uso = true;
        pagina->ultima_ref = contador_lru;
        contador_lru++;
        pthread_mutex_unlock(&mutex_marcos);

        log_info(logger, "WRITE %s:%s - Página %d (Marco %d) - Offset %d - %d bytes escritos",
                 file, tag, nro_pagina, pagina->marco, desplazamiento, bytes_a_escribir);

        // Avanzar
        bytes_escritos += bytes_a_escribir;
        direccion_logica += bytes_a_escribir;
    }
    return LISTO_OK;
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
    int marco_victima = -1;
    int min_ts = -1; 
    // Inicializamos con un valor muy alto o manejamos la primera iteración

    for (int i = 0; i < cant_marcos; i++) {
        t_pagina* pag = tabla_marcos[i];

        // Si el marco está asignado a una página
        if (pag != NULL) {
            // Si es el primero que revisamos o es más viejo que el actual candidato
            if (marco_victima == -1 || pag->ultima_ref < min_ts) {
                min_ts = pag->ultima_ref;
                marco_victima = i;
            }
        }
    }

    // Retornamos solo el índice. NO modificamos 'presente' aquí.
    // La función obtener_pagina se encarga del Write-Back y de invalidarla.
    return marco_victima;
}

// ------------ALGORITMO CLOCK-M -------------------
int reemplazo_CLOCKM(void) {
    // Intentamos encontrar víctima en un bucle que cubre los pasos.
    // El while(1) es seguro porque eventualmente todos los bits de Uso serán 0 
    // y encontrará a alguien en el paso 1 o 2 de la segunda vuelta.
    
    while (1) {
        // --- PASO 1: Buscar U=0, M=0 ---
        // No modificamos bit de uso aquí
        for (int i = 0; i < cant_marcos; i++) {
            int indice = (puntero_clock + i) % cant_marcos;
            t_pagina* pag = tabla_marcos[indice];

            if (pag == NULL) continue; // Por seguridad

            if (!pag->uso && !pag->modificada) {
                // Encontrado (0, 0)
                puntero_clock = (indice + 1) % cant_marcos;
                return indice; // Devolvemos el marco víctima
            }
        }

        // --- PASO 2: Buscar U=0, M=1 (Y bajar banderas de Uso) ---
        for (int i = 0; i < cant_marcos; i++) {
            int indice = (puntero_clock + i) % cant_marcos;
            t_pagina* pag = tabla_marcos[indice];

            if (pag == NULL) continue;

            if (!pag->uso && pag->modificada) {
                // Encontrado (0, 1)
                puntero_clock = (indice + 1) % cant_marcos;
                return indice;
            }

            // Si U=1, le damos una "segunda oportunidad" (Clock)
            // Esto es crucial para que la siguiente vuelta del algoritmo encuentre candidatos.
            if (pag->uso) {
                pag->uso = false;
            }
        }
        
        // Si llegamos acá, no encontró nada en la primera vuelta completa de Paso 1 y Paso 2.
        // Como en el Paso 2 bajamos los bits de Uso, al volver arriba (al while(1)),
        // el Paso 1 ahora encontrará páginas que antes tenían U=1 y ahora tienen U=0.
    }
}

int escribir_pagina_en_storage(t_pagina* pagina, int query_id) {
    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = OP_WRITE_BLOCK;
    crear_buffer(paquete); 

    // 3. Carga de datos al buffer

    cargar_string_buffer(paquete->buffer, pagina->file);
    cargar_string_buffer(paquete->buffer, pagina->tag);
    cargar_int_buffer(paquete->buffer, pagina->nro_pagina);

    // Obtener la dirección y los bytes a enviar
    void* dir = direccion_marco(pagina->marco);

    pthread_mutex_lock(&mutex_memoria_interna);
    agregar_a_paquete(paquete, dir, tam_marco);
    pthread_mutex_unlock(&mutex_memoria_interna);

    cargar_int_buffer(paquete->buffer, query_id);

    // 4. Envío y Liberación de Recursos
    enviar_paquete(paquete, socket_storage);
    
    eliminar_paquete(paquete);

    int cod_op = recibir_operacion(socket_storage, logger);

    if(cod_op != LISTO_OK){
        // Acá NO hacemos exit, devolvemos el error (ej: ESPACIO_INSUFICIENTE)
        log_error(logger, "Fallo Write-Back en Storage. Error: %d", cod_op);
        return cod_op;
    } 
    return LISTO_OK;

}

