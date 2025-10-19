#include <storage.h>
#include <commons/string.h>
#include <commons/string.h>
#include <commons/bitarray.h>
#include <commons/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <pthread.h>
#include <structs.h>

// Variables globales de la config
extern char* punto_montaje;
extern t_log* logger;
extern bool fresh_start;
extern int block_size;
extern int fs_size;
extern bool fresh_start;
extern int retardo_operacion;
extern int retardo_aceso_bloque;

// Variables globales seteadas aca
int cant_bloques = 0;
t_storage_fs* fs = NULL;

extern pthread_mutex_t mutex_bitmap;
extern pthread_mutex_t mutex_hash_index;
extern pthread_mutex_t mutex_metadata;

#define BLOCKS_INDEX_FILENAME "/fs/blocks_hash_index.config"
#define BITMAP_FILENAME "/fs/bitmap.bin"
#define TMP_SUFFIX ".tmp"

int mkdir_si_no_existe(char* dir) {
    if (mkdir(dir, 0777) == -1 && errno != EEXIST) return -1;
    return 0;
}

int setear_o_usar_fs() {
    if (!logger || !punto_montaje || fs_size <= 0 || block_size <= 0) {
        if (logger) log_error(logger, "Parámetros inválidos en setear_o_usar_fs");
        return -1;
    }

    cant_bloques = fs_size / block_size;
    if (cant_bloques <= 0) {
        log_error(logger, "FS inválido: fs_size=%d, block_size=%d", fs_size, block_size);
        return -2;
    }

    // Inicialización del struct si es la primera vez
    if (fs == NULL) {
        fs = malloc(sizeof(t_storage_fs));
        fs->fs_size = fs_size;
        fs->block_size = block_size;
        fs->block_count = cant_bloques;
    }

    // Paths principales
    char* dir_blocks   = string_from_format("%s/physical_blocks",             punto_montaje);
    char* dir_files    = string_from_format("%s/files",                       punto_montaje);
    char* path_bitmap  = string_from_format("%s/bitmap.bin",                  punto_montaje);
    char* path_superblock = string_from_format("%s/superblock.config",        punto_montaje);
    char* path_hashidx = string_from_format("%s/blocks_hash_index.config",    punto_montaje);

    strncpy(fs->bitmap_path, path_bitmap, MAX_BLOCK_PATH);
    strncpy(fs->superblock_path, path_superblock, MAX_BLOCK_PATH);
    strncpy(fs->physical_blocks_dir, dir_blocks, MAX_BLOCK_PATH);
    strncpy(fs->files_dir, dir_files, MAX_BLOCK_PATH);
    strncpy(fs->hash_index_path, path_hashidx, MAX_BLOCK_PATH);

    if (fresh_start) {
        // Limpiar lo anterior (no toca superblock.cfg)
        char* cmd_rm = string_from_format(
            "rm -rf '%s/physical_blocks' '%s/files' '%s/bitmap.bin' '%s/blocks_hash_index.config'",
            punto_montaje, punto_montaje, punto_montaje, punto_montaje
        );
        system(cmd_rm);
        free(cmd_rm);

        // Crear carpetas base
        char* cmd_mk_blocks = string_from_format("mkdir -p '%s'", dir_blocks);
        char* cmd_mk_files  = string_from_format("mkdir -p '%s'", dir_files);
        if (system(cmd_mk_blocks) != 0 || system(cmd_mk_files) != 0) {
            log_error(logger, "No pude crear carpetas base del FS");
            free(cmd_mk_blocks); 
            free(cmd_mk_files);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        free(cmd_mk_blocks); 
        free(cmd_mk_files);

        // bitmap.bin
        int bytes_bitmap = (cant_bloques + 7) / 8;
        int bfd = open(path_bitmap, O_CREAT | O_TRUNC | O_RDWR, 0644);
        if (bfd < 0) {
            log_error(logger, "bitmap: open: %s", strerror(errno));
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        if (ftruncate(bfd, bytes_bitmap) != 0) {
            log_error(logger, "bitmap: ftruncate: %s", strerror(errno));
            close(bfd);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        void* mappeo = mmap(NULL, bytes_bitmap, PROT_READ | PROT_WRITE, MAP_SHARED, bfd, 0);
        if (mappeo == MAP_FAILED) {
            log_error(logger, "bitmap: mmap: %s", strerror(errno));
            close(bfd);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        t_bitarray* bm = bitarray_create_with_mode((char*)mappeo, bytes_bitmap, LSB_FIRST);
        for (int i = 0; i < cant_bloques; i++) bitarray_clean_bit(bm, i);

        fs->bitmap = bm;

        // Bloques físicos
        for (int i = 0; i < cant_bloques; i++) {
            char* path_b = string_from_format("%s/block%04d.dat", dir_blocks, i);
            int fd = open(path_b, O_CREAT | O_RDWR, 0644);
            if (fd < 0) {
                log_error(logger, "bloques: open(%s): %s", path_b, strerror(errno));
                free(path_b);
                bitarray_destroy(bm); 
                munmap(mappeo, bytes_bitmap); 
                close(bfd);
                free(dir_blocks); 
                free(dir_files); 
                free(path_bitmap); 
                free(path_hashidx); 
                free(path_superblock);
                return -99;
            }
            if (ftruncate(fd, block_size) != 0) {
                log_error(logger, "bloques: ftruncate: %s", strerror(errno));
                close(fd);
                free(path_b);
                bitarray_destroy(bm); 
                munmap(mappeo, bytes_bitmap); 
                close(bfd);
                free(dir_blocks); 
                free(dir_files); 
                free(path_bitmap); 
                free(path_hashidx); 
                free(path_superblock);
                return -99;
            }
            if (i == 0) { // llenar block0000 con 0x00 reales
                void* ceros = calloc(1, block_size);
                if (!ceros) {
                    log_error(logger, "bloques: sin memoria para ceros");
                    close(fd); 
                    free(path_b);
                    bitarray_destroy(bm); 
                    munmap(mappeo, bytes_bitmap); 
                    close(bfd);
                    free(dir_blocks); 
                    free(dir_files); 
                    free(path_bitmap); 
                    free(path_hashidx); 
                    free(path_superblock);
                    return -99;
                }
                ssize_t wr = write(fd, ceros, block_size);
                free(ceros);
                if (wr != block_size) {
                    log_error(logger, "bloques: escribir ceros en block0000");
                    close(fd); 
                    free(path_b);
                    bitarray_destroy(bm); 
                    munmap(mappeo, bytes_bitmap); 
                    close(bfd);
                    free(dir_blocks); 
                    free(dir_files); 
                    free(path_bitmap); 
                    free(path_hashidx); 
                    free(path_superblock);
                    return -99;
                }
            }
            close(fd);
            free(path_b);
        }

        bitarray_set_bit(bm, 0);
        msync(bm->bitarray, bm->size, MS_SYNC);

        // initial_file:BASE + logical_blocks/000000.dat
        char* dir_file = string_from_format("%s/initial_file",   dir_files);
        char* dir_tag  = string_from_format("%s/BASE",           dir_file);
        char* dir_logs = string_from_format("%s/logical_blocks", dir_tag);
        char* cmd_mk_f = string_from_format("mkdir -p '%s'", dir_logs);
        if (system(cmd_mk_f) != 0) {
            log_error(logger, "No pude crear initial_file:BASE");
            free(cmd_mk_f); free(dir_file); free(dir_tag); free(dir_logs);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx); free(path_superblock);
            return -99;
        }
        free(cmd_mk_f);

        char* log0 = string_from_format("%s/000000.dat", dir_logs);
        char* fis0 = string_from_format("%s/block%04d.dat", dir_blocks, 0);
        unlink(log0);
        if (link(fis0, log0) != 0) {
            log_error(logger, "link inicial (hard link): %s", strerror(errno));
            free(dir_file); free(dir_tag); free(dir_logs); free(log0); free(fis0);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx); free(path_superblock);
            return -99;
        }

        // metadata.cfg
        char* meta = string_from_format("%s/metadata.cfg", dir_tag);
        FILE* f = fopen(meta, "w");
        if (!f) {
            log_error(logger, "metadata: %s", strerror(errno));
            free(dir_file); free(dir_tag); free(dir_logs); free(log0); free(fis0); free(meta);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx); free(path_superblock);
            return -99;
        }
        fprintf(f, "TAMAÑO=%d\n", block_size);   // con Ñ
        fprintf(f, "ESTADO=WORK_IN_PROGRESS\n");
        fprintf(f, "BLOCKS=[0]\n");              // 1 bloque lógico apuntando al físico 0
        fclose(f);

        // blocks_hash_index.config + MD5 de block0000
        int hfd = open(path_hashidx, O_CREAT | O_TRUNC | O_RDWR, 0644);
        if (hfd >= 0) close(hfd);
        int fd0 = open(fis0, O_RDONLY);
        if (fd0 >= 0) {
            void* b0 = mmap(NULL, block_size, PROT_READ, MAP_SHARED, fd0, 0);
            if (b0 != MAP_FAILED) {
                char* md5 = crypto_md5(b0, (size_t)block_size);
                if (md5) {
                    FILE* hi = fopen(path_hashidx, "a");
                    if (hi) { 
                        fprintf(hi, "%s=block%04d\n", md5, 0); 
                        fclose(hi); 
                    }
                    free(md5);
                }
                munmap(b0, block_size);
            }
            close(fd0);
        }

        log_info(logger, "FS creado. Bloques=%d, BlockSize=%d (initial_file:BASE)", cant_bloques, block_size);
        free(dir_file); 
        free(dir_tag); 
        free(dir_logs); 
        free(log0); 
        free(fis0); 
        free(meta);

    } else {
        // Usar lo existente
        struct stat st;
        if (stat(dir_blocks, &st) != 0 || !S_ISDIR(st.st_mode)) {
            log_error(logger, "Falta carpeta: %s", dir_blocks);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        if (stat(dir_files, &st) != 0 || !S_ISDIR(st.st_mode)) {
            log_error(logger, "Falta carpeta: %s", dir_files);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }

        for (int i = 0; i < cant_bloques; i++) {
            char* path_b = string_from_format("%s/block%04d.dat", dir_blocks, i);
            int fd = open(path_b, O_RDONLY);
            if (fd < 0) {
                log_error(logger, "Falta bloque físico: %s", path_b);
                free(path_b);
                free(dir_blocks); 
                free(dir_files); 
                free(path_bitmap); 
                free(path_hashidx); 
                free(path_superblock);
                return -99;
            }
            off_t sz = lseek(fd, 0, SEEK_END);
            close(fd);
            if (sz != block_size) {
                log_error(logger, "Tamaño inesperado en %s (esperado %d, real %ld)", path_b, block_size, (long)sz);
                free(path_b);
                free(dir_blocks); 
                free(dir_files); 
                free(path_bitmap); 
                free(path_hashidx); 
                free(path_superblock);
                return -99;
            }
            free(path_b);
        }

        int bytes_bitmap = (cant_bloques + 7) / 8;
        int bfd = open(path_bitmap, O_RDWR);
        if (bfd < 0) {
            log_error(logger, "bitmap inexistente: %s", path_bitmap);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        void* mappeo = mmap(NULL, bytes_bitmap, PROT_READ | PROT_WRITE, MAP_SHARED, bfd, 0);
        if (mappeo == MAP_FAILED) {
            log_error(logger, "bitmap: mmap: %s", strerror(errno));
            close(bfd);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx); 
            free(path_superblock);
            return -99;
        }
        t_bitarray* bm = bitarray_create_with_mode((char*)mappeo, bytes_bitmap, LSB_FIRST);

        fs->bitmap = bm;

        close(bfd);

        log_info(logger, "FS existente OK. Bloques=%d, BlockSize=%d", cant_bloques, block_size);
    }

    // liberar paths
    free(dir_blocks); 
    free(dir_files); 
    free(path_bitmap); 
    free(path_hashidx);
    free(path_superblock);

    return 0;
}

int reservar_bloque_fisico(t_storage_fs* fs) {
    pthread_mutex_lock(&mutex_bitmap);
    for (int i = 0; i < fs->block_count; i++) {
        if (!bitarray_test_bit(fs->bitmap, i)) {
            bitarray_set_bit(fs->bitmap, i);
            msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
            pthread_mutex_unlock(&mutex_bitmap);
            return i;
        }
    }
    pthread_mutex_unlock(&mutex_bitmap);
    return -1;
}

void liberar_bloque_fisico(t_storage_fs* fs, int bloque) {
    pthread_mutex_lock(&mutex_bitmap);
    bitarray_clean_bit(fs->bitmap, bloque);
    msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
    pthread_mutex_unlock(&mutex_bitmap);
}

int crear_logical_block(t_storage_fs* fs, char* logical_path, int bloque_fisico) {
    char physical_path[512];
    snprintf(physical_path, sizeof(physical_path), "%s/block%04d.dat", fs->physical_blocks_dir, bloque_fisico);
    unlink(logical_path);
    return link(physical_path, logical_path);
}

int eliminar_logical_block(char* logical_path) {
    return unlink(logical_path);
}

int actualizar_metadata_config(char* path_metadata, int nuevo_tamanio, char* blocks_str) {
    t_config* meta = config_create((char*)path_metadata);
    if (!meta) return -1;
    config_set_value(meta, "TAMAÑO", string_itoa(nuevo_tamanio));
    config_set_value(meta, "BLOCKS", (char*)blocks_str);
    config_save(meta);
    config_destroy(meta);
    return 0;
}


// Auxiliar para obtener el path de metadata de un File:Tag
char* path_metadata(char* file, char* tag) {
    return string_from_format("%s/files/%s/%s/metadata.cfg", punto_montaje, file, tag);
}

// Auxiliar para crear el directorio de un File:Tag 
void crear_directorio_file_tag(char* file, char* tag) {
    char* dir_file = string_from_format("%s/files/%s", punto_montaje, file);
    char* dir_tag  = string_from_format("%s/%s", dir_file, tag);
    char* dir_logical = string_from_format("%s/logical_blocks", dir_tag);

    mkdir_si_no_existe(dir_file);
    mkdir_si_no_existe(dir_tag);
    mkdir_si_no_existe(dir_logical);   // <-- faltaba

    free(dir_logical);
    free(dir_tag);
    free(dir_file);
}


// Asignar bloques físicos a un File:Tag para alcanzar el nuevo tamaño
// CAMBIO: los lógicos nuevos apuntan a físico 0 (hard link al bloque 0).
void asignar_bloques_logicos(t_file_tag_metadata* meta, int nuevo_tamanio, int block_size, t_bitarray* bitmap, int total_blocks) {
    (void)total_blocks; // ya no usamos esto

    pthread_mutex_lock(&mutex_bitmap);

    uint32_t nuevos_bloques = (nuevo_tamanio <= 0) ? 0u : (uint32_t)((nuevo_tamanio + block_size - 1) / block_size);
    if (nuevos_bloques <= meta->block_count) {
        pthread_mutex_unlock(&mutex_bitmap);
        return;
    }

    // Asegurar que el bloque físico 0 quede marcado como usado
    if (!bitarray_test_bit(bitmap, 0)) {
        bitarray_set_bit(bitmap, 0);
    }

    int* nuevo_vec = realloc(meta->block_numbers, sizeof(int) * nuevos_bloques);
    if (!nuevo_vec) {
        // acá deberías manejar "sin memoria" si tu protocolo lo distingue
        pthread_mutex_unlock(&mutex_bitmap);
        return;
    }
    meta->block_numbers = nuevo_vec;

    for (uint32_t i = meta->block_count; i < nuevos_bloques; ++i) {
        meta->block_numbers[i] = 0; // todos los nuevos lógicos → físico 0
    }
    meta->block_count = nuevos_bloques;

    // persistir bitmap (por si marcamos el 0)
    msync(bitmap->bitarray, bitmap->size, MS_SYNC);
    pthread_mutex_unlock(&mutex_bitmap);
}



// Desasignar bloques físicos sobrantes de un File:Tag
void desasignar_bloques_logicos(t_file_tag_metadata* meta, int nuevo_tamanio, t_bitarray* bitmap, int block_size) {
    pthread_mutex_lock(&mutex_bitmap);
    uint32_t nuevos_bloques = (nuevo_tamanio + block_size - 1) / block_size;
    if (nuevos_bloques >= meta->block_count) {
        pthread_mutex_unlock(&mutex_bitmap);
        return;
    }

    for (uint32_t i = nuevos_bloques; i < meta->block_count; ++i) {
        int bloque = meta->block_numbers[i];
        bitarray_clean_bit(bitmap, bloque);
    }
    meta->block_count = nuevos_bloques;
    meta->block_numbers = realloc(meta->block_numbers, sizeof(int) * (nuevos_bloques > 0 ? nuevos_bloques : 1));
    if (nuevos_bloques == 0) {
        free(meta->block_numbers);
        meta->block_numbers = NULL;
    }

    msync(bitmap->bitarray, bitmap->size, MS_SYNC);
    pthread_mutex_unlock(&mutex_bitmap);
}


// Copiar los bloques físicos de un File:Tag a otro (TAG/clonado)
void copiar_bloques_file_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, int block_size) {
    for (uint32_t i = 0; i < meta_src->block_count; ++i) {
        char src_block_path[256], dst_block_path[256];
        snprintf(src_block_path, sizeof(src_block_path), "%s/fs/physical_blocks/block%04d.dat", punto_montaje, meta_src->block_numbers[i]);
        snprintf(dst_block_path, sizeof(dst_block_path), "%s/fs/physical_blocks/block%04d.dat", punto_montaje, meta_dst->block_numbers[i]);

        FILE* src = fopen(src_block_path, "rb");
        FILE* dst = fopen(dst_block_path, "wb");
        if (src && dst) {
            char* buffer = malloc(block_size);
            fread(buffer, 1, block_size, src);
            fwrite(buffer, 1, block_size, dst);
            free(buffer);
            fclose(src);
            fclose(dst);
        } else {
            if (src) fclose(src);
            if (dst) fclose(dst);
        }
    }
}

// Leer datos de un bloque físico de un File:Tag
void read_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_lectura, char* buffer, t_file_tag_metadata* meta, int block_size) {
    pthread_mutex_lock(&mutex_metadata);
    int bloque_idx = base_direccion / block_size;
    int offset = base_direccion % block_size;
    int block_nro = meta->block_numbers[bloque_idx];
    char block_path[256];
    snprintf(block_path, sizeof(block_path), "%s/fs/physical_blocks/block%04d.dat", punto_montaje, block_nro);

    FILE* f = fopen(block_path, "rb");
    if (f) {
        fseek(f, offset, SEEK_SET);
        fread(buffer, 1, tamanio_lectura, f);
        fclose(f);
    }
    pthread_mutex_unlock(&mutex_metadata);
}

// Escribir datos en un bloque físico de un File:Tag
void write_block_file_tag(char* file, char* tag, int base_direccion, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, int block_size) {
    pthread_mutex_lock(&mutex_bitmap);
    pthread_mutex_lock(&mutex_metadata);
    int bloque_idx = base_direccion / block_size;
    int offset = base_direccion % block_size;
    int block_nro = meta->block_numbers[bloque_idx];
    char block_path[256];
    snprintf(block_path, sizeof(block_path), "%s/fs/physical_blocks/block%04d.dat", punto_montaje, block_nro);

    FILE* f = fopen(block_path, "r+b");
    if (f) {
        fseek(f, offset, SEEK_SET);
        fwrite(buffer, 1, tamanio_escritura, f);
        fclose(f);
    }
    pthread_mutex_unlock(&mutex_metadata);
    pthread_mutex_unlock(&mutex_bitmap);
}

// Libera todos los bloques físicos usados por un File:Tag en el bitmap
void liberar_bloques_file_tag(t_file_tag_metadata* meta, t_bitarray* bitmap) {
    pthread_mutex_lock(&mutex_bitmap);
    if (!meta || !bitmap || !meta->block_numbers) {
        pthread_mutex_unlock(&mutex_bitmap);
        return;
    }
    
    for (uint32_t i = 0; i < meta->block_count; i++) {
        int bloque = meta->block_numbers[i];
        if (bitarray_test_bit(bitmap, bloque)) {
            bitarray_clean_bit(bitmap, bloque);
        }
    }

    msync(bitmap->bitarray, bitmap->size, MS_SYNC);
    pthread_mutex_unlock(&mutex_bitmap);
}

// Devuelve el número de hard links a un archivo.
// La usaremos para saber si un bloque físico puede ser liberado.
long obtener_link_count(const char* path) {
    struct stat st;
    if (stat(path, &st) == -1) {
        // Si el archivo no existe o hay otro error, no tiene links.
        return 0;
    }
    return st.st_nlink;
}


/**
 * @brief Agranda un File:Tag, agregando nuevos bloques lógicos que apuntan al bloque físico 0.
 */
void agrandar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger) {
    uint32_t bloques_actuales = meta->block_count;
    uint32_t bloques_necesarios = (nuevo_tamanio + block_size - 1) / block_size;

    if (bloques_necesarios <= bloques_actuales) return;

    // 1. Redimensionar el array de bloques en la metadata
    int* nuevos_bloques_ptr = realloc(meta->block_numbers, bloques_necesarios * sizeof(int));
    if (!nuevos_bloques_ptr) {
        log_error(logger, "## %d - TRUNCATE (agrandar): No hay memoria para la lista de bloques", query_id);
        return; // En un caso real, deberías notificar el error al worker
    }
    meta->block_numbers = nuevos_bloques_ptr;

    // 2. Crear los nuevos hard links apuntando al bloque físico 0
    char* path_bloque_fisico_0 = string_from_format("%s/physical_blocks/block0000.dat", punto_montaje);

    for (uint32_t i = bloques_actuales; i < bloques_necesarios; i++) {
        meta->block_numbers[i] = 0; // Apunta al bloque físico 0

        char* path_bloque_logico = string_from_format("%s/files/%s/%s/logical_blocks/%06u.dat",
                                                      punto_montaje, meta->file_name, meta->tag_name, i);

        // Creamos el hard link
        if (link(path_bloque_fisico_0, path_bloque_logico) != 0) {
            log_error(logger, "## %d - TRUNCATE (agrandar): Error al crear hard link %s -> %s",
                      query_id, path_bloque_fisico_0, path_bloque_logico);
        } else {
            log_info(logger, "## %d - Hard Link Agregado: %s:%s - bloque lógico %u al bloque físico 0",
                     query_id, meta->file_name, meta->tag_name, i);
        }
        free(path_bloque_logico);
    }

    free(path_bloque_fisico_0);
    meta->block_count = bloques_necesarios;
}

/**
 * @brief Achica un File:Tag, eliminando bloques lógicos y liberando los físicos si ya no son referenciados.
 */
void achicar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger) {
    uint32_t bloques_actuales = meta->block_count;
    uint32_t bloques_nuevos = (nuevo_tamanio + block_size - 1) / block_size;
    if (nuevo_tamanio == 0) bloques_nuevos = 0; // Caso especial para tamaño 0

    if (bloques_nuevos >= bloques_actuales) return;

    // 1. Eliminar los hard links y verificar si se pueden liberar los bloques físicos
    for (uint32_t i = bloques_nuevos; i < bloques_actuales; i++) {
        int nro_bloque_fisico = meta->block_numbers[i];

        // Path al bloque lógico que vamos a borrar
        char* path_bloque_logico = string_from_format("%s/files/%s/%s/logical_blocks/%06u.dat",
                                                      punto_montaje, meta->file_name, meta->tag_name, i);

        // Path al bloque físico para chequear sus links
        char* path_bloque_fisico = string_from_format("%s/physical_blocks/block%04d.dat",
                                                       punto_montaje, nro_bloque_fisico);

        // Borramos el hard link
        if (unlink(path_bloque_logico) == 0) {
            log_info(logger, "## %d - Hard Link Eliminado: %s:%s - bloque lógico %u al bloque físico %d",
                     query_id, meta->file_name, meta->tag_name, i, nro_bloque_fisico);

            // Verificamos si el bloque físico quedó sin referencias (solo queda la de physical_blocks)
            if (obtener_link_count(path_bloque_fisico) <= 1) {
                pthread_mutex_lock(&mutex_bitmap);
                bitarray_clean_bit(fs->bitmap, nro_bloque_fisico);
                msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
                pthread_mutex_unlock(&mutex_bitmap);

                log_info(logger, "## %d - Bloque Físico Liberado: %d", query_id, nro_bloque_fisico);
                // Aquí también deberías eliminar la entrada del hash en blocks_hash_index.config
            }
        } else {
            log_warning(logger, "## %d - TRUNCATE (achicar): No se pudo eliminar el hard link %s", query_id, path_bloque_logico);
        }

        free(path_bloque_logico);
        free(path_bloque_fisico);
    }

    // 2. Actualizar la metadata
    meta->block_count = bloques_nuevos;
    if (bloques_nuevos > 0) {
        int* nuevos_bloques_ptr = realloc(meta->block_numbers, bloques_nuevos * sizeof(int));
        if (nuevos_bloques_ptr) {
            meta->block_numbers = nuevos_bloques_ptr;
        }
    } else {
        free(meta->block_numbers);
        meta->block_numbers = NULL;
    }
}

char* calcular_hash_bloque(int nro_bloque_fisico, t_log* logger) {
    char path_bloque[256];
    snprintf(path_bloque, sizeof(path_bloque), "%s/physical_blocks/block%04d.dat", punto_montaje, nro_bloque_fisico);

    int fd = open(path_bloque, O_RDONLY);
    if (fd == -1) {
        log_error(logger, "COMMIT: No se pudo abrir el bloque fisico %d para hashear", nro_bloque_fisico);
        return NULL;
    }

    void* contenido = mmap(NULL, block_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (contenido == MAP_FAILED) {
        log_error(logger, "COMMIT: mmap fallo en el bloque %d", nro_bloque_fisico);
        close(fd);
        return NULL;
    }

    char* hash_md5 = crypto_md5(contenido, block_size);

    munmap(contenido, block_size);
    close(fd);

    return hash_md5;
}

int buscar_nro_bloque_por_hash(const char* hash, t_log* logger) {
    char path_indice[256];
    snprintf(path_indice, sizeof(path_indice), "%s/blocks_hash_index.config", punto_montaje);

    // Usamos un mutex para proteger el acceso al archivo de hashes
    pthread_mutex_lock(&mutex_hash_index);

    t_config* config_hash = config_create(path_indice);
    if (!config_hash) {
        pthread_mutex_unlock(&mutex_hash_index);
        return -1;
    }

    int nro_bloque = -1;
    if (config_has_property(config_hash, (char*)hash)) {
        char* valor = config_get_string_value(config_hash, (char*)hash);
        if (sscanf(valor, "block%04d", &nro_bloque) != 1) {
            nro_bloque = -1; // Falló el parseo
        }
    }

    config_destroy(config_hash);
    pthread_mutex_unlock(&mutex_hash_index);
    return nro_bloque;
}

void agregar_hash_a_indice(const char* hash, int nro_bloque_fisico, t_log* logger) {
    char path_indice[256];
    snprintf(path_indice, sizeof(path_indice), "%s/blocks_hash_index.config", punto_montaje);

    pthread_mutex_lock(&mutex_hash_index);

    FILE* f = fopen(path_indice, "a");
    if (!f) {
        log_error(logger, "COMMIT: No se pudo abrir %s para agregar el hash", path_indice);
        pthread_mutex_unlock(&mutex_hash_index);
        return;
    }

    fprintf(f, "%s=block%04d\n", hash, nro_bloque_fisico);
    fclose(f);

    pthread_mutex_unlock(&mutex_hash_index);
}

int bitmap_marcar_libre(const char* punto_montaje, int nro_bloque, t_log* logger) {
    if (!punto_montaje) return -1;

    char* path = string_from_format("%s%s", punto_montaje, BITMAP_FILENAME);
    if (!path) return -1;

    int fd = open(path, O_RDWR);
    if (fd == -1) {
        log_error(logger, "bitmap_marcar_libre: no se pudo abrir bitmap %s: %s", path, strerror(errno));
        free(path);
        return -1;
    }

    /* Adquirir lock exclusivo (blocking) sobre el archivo para evitar concurrencia */
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = 0;
    fl.l_len = 0; // todo el archivo
    if (fcntl(fd, F_SETLKW, &fl) == -1) {
        log_warning(logger, "bitmap_marcar_libre: fcntl(F_SETLKW) falló para %s: %s", path, strerror(errno));
        // continuamos, pero es potencial riesgo de carrera
    }

    /* Obtener tamaño del archivo */
    struct stat st;
    if (fstat(fd, &st) != 0) {
        log_error(logger, "bitmap_marcar_libre: fstat falló en %s: %s", path, strerror(errno));
        // liberar lock
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }
    off_t bytes = st.st_size;
    if (bytes <= 0) {
        log_error(logger, "bitmap_marcar_libre: bitmap vacío o tamaño inválido (%ld) en %s", (long)bytes, path);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* Leer todo el bitmap en buffer */
    char* buffer = malloc(bytes);
    if (!buffer) {
        log_error(logger, "bitmap_marcar_libre: malloc falló");
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) == -1) {
        log_error(logger, "bitmap_marcar_libre: lseek SEEK_SET falló: %s", strerror(errno));
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }
    ssize_t rr = read(fd, buffer, bytes);
    if (rr < 0 || rr != bytes) {
        log_warning(logger, "bitmap_marcar_libre: se leyeron %zd bytes, se esperaban %ld", rr, (long)bytes);
        if (rr < 0) {
            log_error(logger, "bitmap_marcar_libre: read fallo: %s", strerror(errno));
            free(buffer);
            struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd, F_SETLK, &flu);
            close(fd);
            free(path);
            return -1;
        }
    }

    /* Crear bitarray sobre el buffer */
    t_bitarray* ba = bitarray_create_with_mode(buffer, bytes, LSB_FIRST);
    if (!ba) {
        log_error(logger, "bitmap_marcar_libre: no se pudo crear bitarray");
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* Validar índice */
    size_t total_bits = bytes * 8;
    if ((size_t)nro_bloque < 0 || (size_t)nro_bloque >= total_bits) {
        log_error(logger, "bitmap_marcar_libre: nro_bloque %d fuera de rango (bits totales: %zu)", nro_bloque, total_bits);
        bitarray_destroy(ba);
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* Limpiar el bit (marcar libre) */
    bitarray_clean_bit(ba, nro_bloque);

    /* Escribir el buffer modificado en un archivo temporal y renombrar atómicamente */
    char* tmp_template = string_from_format("%s%s%sXXXXXX", punto_montaje, BITMAP_FILENAME, TMP_SUFFIX);
    if (!tmp_template) {
        log_error(logger, "bitmap_marcar_libre: string_from_format falló para tmp_template");
        bitarray_destroy(ba);
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    int tmp_fd = mkstemp(tmp_template);
    if (tmp_fd == -1) {
        log_error(logger, "bitmap_marcar_libre: mkstemp fallo para %s: %s", tmp_template, strerror(errno));
        free(tmp_template);
        bitarray_destroy(ba);
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* Opcional: forzar permisos */
    if (fchmod(tmp_fd, 0644) != 0) {
        log_warning(logger, "bitmap_marcar_libre: fchmod falló en tmp %s: %s", tmp_template, strerror(errno));
    }

    /* Escribir buffer completo al temporal */
    ssize_t ww = pwrite(tmp_fd, buffer, bytes, 0);
    if (ww != bytes) {
        log_error(logger, "bitmap_marcar_libre: pwrite escribió %zd de %ld bytes en %s: %s", ww, (long)bytes, tmp_template, strerror(errno));
        close(tmp_fd);
        remove(tmp_template);
        free(tmp_template);
        bitarray_destroy(ba);
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* fsync del tmp */
    if (fsync(tmp_fd) != 0) {
        log_warning(logger, "bitmap_marcar_libre: fsync fallo en tmp %s: %s", tmp_template, strerror(errno));
    }
    close(tmp_fd);

    /* rename atómico tmp -> original (sobrescribe) */
    if (rename(tmp_template, path) != 0) {
        log_error(logger, "bitmap_marcar_libre: rename fail %s -> %s : %s", tmp_template, path, strerror(errno));
        remove(tmp_template);
        free(tmp_template);
        bitarray_destroy(ba);
        free(buffer);
        struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd, F_SETLK, &flu);
        close(fd);
        free(path);
        return -1;
    }

    /* fsync del directorio para asegurar persistencia del rename */
    {
        char* dirpath = strdup(path);
        char* slash = strrchr(dirpath, '/');
        if (slash) *slash = '\0';
        else {
            free(dirpath);
            dirpath = strdup(".");
        }
        DIR* d = opendir(dirpath);
        if (d != NULL) {
            int dfd = dirfd(d);
            if (dfd != -1) {
                if (fsync(dfd) != 0) {
                    log_warning(logger, "bitmap_marcar_libre: fsync(dir) falló en %s: %s", dirpath, strerror(errno));
                }
            } else {
                log_warning(logger, "bitmap_marcar_libre: dirfd() falló para %s: %s", dirpath, strerror(errno));
            }
            closedir(d);
        } else {
            log_warning(logger, "bitmap_marcar_libre: No se pudo open dir %s: %s", dirpath, strerror(errno));
        }
        free(dirpath);
    }

    /* cleanup */
    bitarray_destroy(ba);
    free(buffer);
    free(tmp_template);

    /* liberar lock */
    struct flock flu = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
    fcntl(fd, F_SETLK, &flu);
    close(fd);

    free(path);
    log_info(logger, "bitmap_marcar_libre: bloque %d marcado LIBRE en bitmap", nro_bloque);
    return 0;
}

int blocks_hash_index_remove_entry_for_block(const char* punto_montaje, int nro_bloque, t_log* logger) {
    if (!punto_montaje) return -1;

    char* path = string_from_format("%s%s", punto_montaje, BLOCKS_INDEX_FILENAME);
    if (!path) return -1;

    /* Abrir original para lectura */
    FILE* f_in = fopen(path, "r");
    if (!f_in) {
        log_warning(logger, "blocks_hash_index_remove_entry_for_block: no existe %s (continuando)", path);
        free(path);
        return 0;
    }

    /* Abrir fd para locking (usamos fcntl para portabilidad en vez de flock) */
    int fd_lock = open(path, O_RDONLY);
    if (fd_lock == -1) {
        log_warning(logger, "blocks_hash_index_remove_entry_for_block: no se pudo open(path) para lock %s : %s", path, strerror(errno));
        /* continuamos sin lock (posible carrera) */
    } else {
        struct flock fl;
        memset(&fl, 0, sizeof(fl));
        fl.l_type = F_WRLCK;    /* lock exclusivo de escritura */
        fl.l_whence = SEEK_SET;
        fl.l_start = 0;
        fl.l_len = 0;           /* lock sobre todo el archivo */

        if (fcntl(fd_lock, F_SETLKW, &fl) == -1) {
            log_warning(logger, "blocks_hash_index_remove_entry_for_block: fcntl(F_SETLKW) falló para %s : %s", path, strerror(errno));
            /* continuamos aún si falla el lock */
        }
    }

    /* Crear plantilla para mkstemp */
    char* tmp_template = string_from_format("%s%s%sXXXXXX", punto_montaje, BLOCKS_INDEX_FILENAME, TMP_SUFFIX);
    if (!tmp_template) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: fallo string_from_format para tmp_template");
        if (fd_lock != -1) { /* intentar desbloquear si abrimos fd_lock */
            struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd_lock, F_SETLK, &fl_unlock);
            close(fd_lock);
        }
        fclose(f_in);
        free(path);
        return -1;
    }

    int tmp_fd = mkstemp(tmp_template);
    if (tmp_fd == -1) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: mkstemp fallo para plantilla %s : %s", tmp_template, strerror(errno));
        if (fd_lock != -1) {
            struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd_lock, F_SETLK, &fl_unlock);
            close(fd_lock);
        }
        fclose(f_in);
        free(path); free(tmp_template);
        return -1;
    }

    /* Ajustar permisos si se desea (opcional) */
    if (fchmod(tmp_fd, 0644) != 0) {
        log_warning(logger, "blocks_hash_index_remove_entry_for_block: fchmod falló en tmp: %s", strerror(errno));
    }

    FILE* f_out = fdopen(tmp_fd, "w");
    if (!f_out) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: fdopen fallo para tmp_fd %d : %s", tmp_fd, strerror(errno));
        close(tmp_fd);
        if (fd_lock != -1) {
            struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd_lock, F_SETLK, &fl_unlock);
            close(fd_lock);
        }
        fclose(f_in);
        free(path); free(tmp_template);
        return -1;
    }

    char target_suffix[32];
    snprintf(target_suffix, sizeof(target_suffix), "=block%04d", nro_bloque);

    char* line = NULL;
    size_t len = 0;
    ssize_t read;
    int removed = 0;

    while ((read = getline(&line, &len, f_in)) != -1) {
        if (read > 0 && line[read - 1] == '\n') line[read - 1] = '\0';

        char* lcopy = str_trim_copy(line); /* debe existir en tu utilitario */
        if (!lcopy) {
            log_error(logger, "blocks_hash_index_remove_entry_for_block: fallo al alocar lcopy");
            continue;
        }

        if (strlen(lcopy) == 0) {
            free(lcopy);
            continue;
        }

        size_t l = strlen(lcopy);
        size_t s = strlen(target_suffix);
        if (l >= s && strcmp(lcopy + l - s, target_suffix) == 0) {
            removed = 1;
            log_info(logger, "blocks_hash_index: eliminando entrada %s", lcopy);
            free(lcopy);
            continue;
        }

        if (fprintf(f_out, "%s\n", lcopy) < 0) {
            log_error(logger, "blocks_hash_index_remove_entry_for_block: fallo al escribir temporal %s: %s", tmp_template, strerror(errno));
            /* continuamos intentando finalizar */
        }

        free(lcopy);
    }

    free(line);
    line = NULL;

    /* Asegurar persistencia del tmp */
    if (fflush(f_out) != 0) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: fflush falló en %s : %s", tmp_template, strerror(errno));
    }
    int fd_out = fileno(f_out);
    if (fd_out == -1) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: fileno fallo en %s", tmp_template);
    } else {
        if (fsync(fd_out) != 0) {
            log_error(logger, "blocks_hash_index_remove_entry_for_block: fsync falló en %s : %s", tmp_template, strerror(errno));
        }
    }

    fclose(f_in);
    fclose(f_out);

    if (!removed) {
        if (remove(tmp_template) != 0) {
            log_warning(logger, "blocks_hash_index_remove_entry_for_block: no se pudo eliminar temporal %s: %s", tmp_template, strerror(errno));
        } else {
            log_debug(logger, "blocks_hash_index_remove_entry_for_block: no se encontraron entradas para block %d (tmp eliminado)", nro_bloque);
        }
        if (fd_lock != -1) {
            struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd_lock, F_SETLK, &fl_unlock);
            close(fd_lock);
        }
        free(path); free(tmp_template);
        return 0;
    }

    /* rename atómico */
    if (rename(tmp_template, path) != 0) {
        log_error(logger, "blocks_hash_index_remove_entry_for_block: rename fail %s -> %s : %s", tmp_template, path, strerror(errno));
        remove(tmp_template);
        if (fd_lock != -1) {
            struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
            fcntl(fd_lock, F_SETLK, &fl_unlock);
            close(fd_lock);
        }
        free(path); free(tmp_template);
        return -1;
    }

    /* fsync del directorio para asegurar persistencia del rename */
    {
        char* dirpath = strdup(path);
        char* slash = strrchr(dirpath, '/');
        if (slash) *slash = '\0';
        else { free(dirpath); dirpath = strdup("."); }

        DIR* d = opendir(dirpath);
        if (d != NULL) {
            int dfd = dirfd(d);
            if (dfd != -1) {
                if (fsync(dfd) != 0) {
                    log_warning(logger, "blocks_hash_index_remove_entry_for_block: fsync(dir) falló en %s: %s", dirpath, strerror(errno));
                }
            } else {
                log_warning(logger, "blocks_hash_index_remove_entry_for_block: dirfd() falló para %s: %s", dirpath, strerror(errno));
            }
            closedir(d);
        } else {
            log_warning(logger, "blocks_hash_index_remove_entry_for_block: No se pudo abrir directorio %s: %s", dirpath, strerror(errno));
        }
        free(dirpath);
    }

    /* liberar lock (unlock con fcntl) */
    if (fd_lock != -1) {
        struct flock fl_unlock = { .l_type = F_UNLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
        fcntl(fd_lock, F_SETLK, &fl_unlock);
        close(fd_lock);
    }

    free(path);
    free(tmp_template);

    log_info(logger, "blocks_hash_index_remove_entry_for_block: entrada(s) removida(s) para block %d", nro_bloque);
    return 0;
}