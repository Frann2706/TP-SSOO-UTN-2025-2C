#include <hello.h>
#include <socket_utils.h>
#include <op_code.h>
#include <protocolo.h>
#include <stdlib.h>
#include <commons/config.h>
#include <commons/collections/list.h>
#include <commons/log.h>
#include <threads.h>
#include <threads_st.h>
#include <handlers.h>
#include <storage.h>
#include <structs.h>

// Variables globales de config
char* punto_montaje = NULL;
t_log* logger;
bool fresh_start = false;
int block_size = 0;
int fs_size = 0;
int retardo_operacion = 0;
int retardo_aceso_bloque = 0;

// Mutex para sincronización
pthread_mutex_t mutex_bitmap = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_hash_index = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex_metadata = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t* mutexes_bloques_fisicos = NULL;


t_list* g_workers_storage = NULL;
pthread_mutex_t mutex_workers = PTHREAD_MUTEX_INITIALIZER;
int total_workers = 0;


void cargar_estructuras();
void leer_configuraciones(t_config* config);

int main(int argc, char* argv[]) {
    
    // Buenas gente leyendo esto, esto lo hago xq 
    // 1 no me gusta codear solo xq sino avanzo mucho y me divierto hablando con ustds, 
    // dsps 2 lo hago para dsps y asi tmb nos ahorramos mucho codigo dsps
    
    if (argc != 2) {
        printf("Uso: %s [archivo_config]", argv[0]);
        return EXIT_FAILURE;
    }

    char* config_path = argv[1];
    char* DEFAULT_CONFIG_DIR  = "./configsSTORAGE/ConfigStorage";
    char ruta_completa[256];
    snprintf(ruta_completa, sizeof(ruta_completa), "%s%s.cfg", DEFAULT_CONFIG_DIR, config_path);
    

    logger = iniciar_logger("Storage.log", "STORAGE", LOG_LEVEL_INFO);
    t_config* config = leer_config(ruta_completa, logger);
    if (!config) {
        log_error(logger, "No se pudo abrir el archivo de configuración");
        return EXIT_FAILURE;
    }

    int puerto_escucha = config_get_int_value(config, "PUERTO_ESCUCHA");

    leer_configuraciones(config);

    cargar_estructuras();

    iniciar_servidor_storage(logger, puerto_escucha);


    return 0;
}











void cargar_estructuras(){
    g_workers_storage = list_create();

    int resultado = setear_o_usar_fs();
    if (resultado != 0) {
        log_error(logger, "Error al inicializar el FS");
        return resultado;
    }

}

void leer_configuraciones(t_config* config){
    char* start = config_get_string_value(config, "FRESH_START");
    if(strcmp(start, "TRUE") == 0){
        fresh_start = true;
        log_info(logger, "# Storage - Fresh Start: TRUE");
    } else {
        fresh_start = false;
        log_info(logger, "# Storage - Fresh Start: FALSE");
    }
    
    punto_montaje = config_get_string_value(config, "PUNTO_MONTAJE");
    retardo_operacion = config_get_int_value(config, "RETARDO_OPERACION");
    retardo_aceso_bloque = config_get_int_value(config, "RETARDO_ACCESO_BLOQUE");

    char path_super[256];
    snprintf(path_super, sizeof(path_super), "%s/superblock.cfg", punto_montaje);
    t_config* super = leer_config(path_super,logger);
    if (!super) {
        log_error(logger, "No pude abrir %s", path_super);
        return EXIT_FAILURE;
    }

    fs_size = config_get_int_value(super, "FS_SIZE");
    block_size = config_get_int_value(super, "BLOCK_SIZE");

}