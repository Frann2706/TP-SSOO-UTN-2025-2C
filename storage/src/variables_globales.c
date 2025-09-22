#include <variables_globales.h>
#include <commons/log.h>
#include <commons/bitarray.h>
#include <stdbool.h>
#include <structs.h>

// Variables globales del módulo storage

char* punto_montaje = NULL;
t_log* logger = NULL;
bool fresh_start = false;
int block_size = 0;
int cant_bloques = 0;
t_storage_fs* fs = NULL;
int retardo_operacion = 0;
int retardo_aceso_bloque = 0;
t_bitarray* bitmap = NULL;
int fs_size = 0;