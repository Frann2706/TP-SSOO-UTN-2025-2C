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
#include <strings.h>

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
extern pthread_mutex_t* mutexes_bloques_fisicos;

#define BLOCKS_INDEX_FILENAME "/blocks_hash_index.config"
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

    // inicializo los mutex por bloque

    mutexes_bloques_fisicos = malloc(sizeof(pthread_mutex_t) * cant_bloques);
    if (!mutexes_bloques_fisicos) {
        log_error(logger, "Error: No se pudo alocar memoria para los mutexes de bloques físicos.");
        // ... Liberar otros recursos y salir
        return -98;
    }

    for (int i = 0; i < cant_bloques; i++) {
        if (pthread_mutex_init(&mutexes_bloques_fisicos[i], NULL) != 0) {
            log_error(logger, "Error: No se pudo inicializar el mutex para el bloque físico %d.", i);
            // ... Liberar otros recursos y salir
            return -98; 
        }
    }
    log_info(logger, "Sincronizacion: %d Mutexes de Bloques Fisicos inicializados.", cant_bloques);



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
void copiar_bloques_file_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag,
                             t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, int block_size) {
    if (!meta_src || !meta_dst) return;

    int max_mutexes = cant_bloques; // cantidad de mutexes inicializados
    for (int i = 0; i < (int)meta_src->block_count; ++i) {
        int nro_fisico_origen = meta_src->block_numbers[i];
        int nro_fisico_destino = (meta_dst->block_numbers && i < (int)meta_dst->block_count) ? meta_dst->block_numbers[i] : -1;

        // Validar índices antes de usar mutex arrays
        if (nro_fisico_origen < 0 || nro_fisico_origen >= max_mutexes ||
            nro_fisico_destino < 0 || nro_fisico_destino >= max_mutexes) {
            log_error(logger, "copiar_bloques_file_tag: índice de bloque fuera de rango (origen=%d dest=%d) i=%d",
                      nro_fisico_origen, nro_fisico_destino, i);
            continue;
        }

        // Caso mismo bloque físico: nada que copiar
        if (nro_fisico_origen == nro_fisico_destino) {
            log_debug(logger, "copiar_bloques_file_tag: mismo bloque %d, se saltea copia (i=%d)",
                      nro_fisico_origen, i);
            continue;
        }

        // Orden global para evitar inversión de orden entre hilos
        int first = (nro_fisico_origen < nro_fisico_destino) ? nro_fisico_origen : nro_fisico_destino;
        int second = (nro_fisico_origen < nro_fisico_destino) ? nro_fisico_destino : nro_fisico_origen;

        log_debug(logger, "copiar_bloques_file_tag: i=%d lock %d then %d", i, first, second);
        pthread_mutex_lock(&mutexes_bloques_fisicos[first]);
        pthread_mutex_lock(&mutexes_bloques_fisicos[second]);

        // Paths
        char src_block_path[256], dst_block_path[256];
        snprintf(src_block_path, sizeof(src_block_path), "%s/physical_blocks/block%04d.dat", punto_montaje, nro_fisico_origen);
        snprintf(dst_block_path, sizeof(dst_block_path), "%s/physical_blocks/block%04d.dat", punto_montaje, nro_fisico_destino);

        FILE* src = fopen(src_block_path, "rb");
        if (!src) {
            log_error(logger, "copiar_bloques_file_tag: fopen src fallo %s (errno=%d)", src_block_path, errno);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
            continue;
        }
        FILE* dst = fopen(dst_block_path, "wb");
        if (!dst) {
            log_error(logger, "copiar_bloques_file_tag: fopen dst fallo %s (errno=%d)", dst_block_path, errno);
            fclose(src);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
            continue;
        }

        char* buffer = malloc(block_size);
        if (!buffer) {
            log_error(logger, "copiar_bloques_file_tag: sin memoria para buffer");
            fclose(src); fclose(dst);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
            pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
            continue;
        }

        size_t read_bytes = fread(buffer, 1, block_size, src);
        if (read_bytes == 0 && ferror(src)) {
            log_error(logger, "copiar_bloques_file_tag: fread fallo en %s", src_block_path);
        }

        size_t written = fwrite(buffer, 1, read_bytes, dst);
        if (written != read_bytes) {
            log_error(logger, "copiar_bloques_file_tag: fwrite parcial %zu de %zu en %s", written, read_bytes, dst_block_path);
        }
        fflush(dst);

        free(buffer);
        fclose(src);
        fclose(dst);

        pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);

        log_debug(logger, "copiar_bloques_file_tag: i=%d copia completada origen=%d dest=%d",
                  i, nro_fisico_origen, nro_fisico_destino);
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

// Escribir datos en un bloque fisico de un File:Tag
// storage.c

int write_block_file_tag(char* file, char* tag, int bloque_idx, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, int query_id){
    if (!file || !tag || !meta || !buffer) return -1;

    // 0) Validación básica del tamaño: se asume escritura de un bloque completo
    if (tamanio_escritura != block_size) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: tamaño de escritura inválido (recibido=%d, esperado=%d)",
                  query_id, tamanio_escritura, block_size);
        return -1;
    }

    // 1) Proteger metadata para trabajar de forma determinista
    pthread_mutex_lock(&mutex_metadata);

    if (bloque_idx < 0 || (uint32_t)bloque_idx >= meta->block_count) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: índice fuera de rango %d (block_count=%u)",
                  query_id, bloque_idx, meta->block_count);
        pthread_mutex_unlock(&mutex_metadata);
        return -1;
    }

    if (meta->state == COMMITED) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: escritura no permitida, %s:%s está COMMITED",
                  query_id, file, tag);
        pthread_mutex_unlock(&mutex_metadata);
        return -1;
    }

    int nro_bloque_fisico_actual = meta->block_numbers[bloque_idx];

    char path_fisico_actual[512];
    snprintf(path_fisico_actual, sizeof(path_fisico_actual),
             "%s/physical_blocks/block%04d.dat",
             punto_montaje, nro_bloque_fisico_actual);

    long links = obtener_link_count(path_fisico_actual);

    // CASO 1: Escritura directa (única referencia al bloque físico)
    if (links <= 1) {
        pthread_mutex_lock(&mutexes_bloques_fisicos[nro_bloque_fisico_actual]);

        // Retardo de acceso a bloque (escritura)
        usleep(retardo_aceso_bloque * 1000);

        FILE* f = fopen(path_fisico_actual, "r+b");
        if (!f) {
            log_error(logger,
                      "##%d - WRITE_BLOCK: no se pudo abrir bloque físico %d para escritura (%s)",
                      query_id, nro_bloque_fisico_actual, strerror(errno));
            pthread_mutex_unlock(&mutexes_bloques_fisicos[nro_bloque_fisico_actual]);
            pthread_mutex_unlock(&mutex_metadata);
            return -5; // E/S
        }

        fseek(f, 0, SEEK_SET);
        size_t written = fwrite(buffer, 1, (size_t)tamanio_escritura, f);
        fflush(f);
        fclose(f);

        pthread_mutex_unlock(&mutexes_bloques_fisicos[nro_bloque_fisico_actual]);
        pthread_mutex_unlock(&mutex_metadata);

        if (written != (size_t)tamanio_escritura) {
            log_error(logger,
                      "##%d - WRITE_BLOCK: escritura incompleta en bloque físico %d (escrito=%zu, esperado=%d)",
                      query_id, nro_bloque_fisico_actual, written, tamanio_escritura);
            return -5;
        }

        log_info(logger,
                 "##%d - Bloque Lógico Escrito %s:%s - Número de Bloque: %d",
                 query_id, file, tag, bloque_idx);
        return 0;
    }

    // CASO 2: Copy-On-Write (hay más de una referencia al bloque físico)
    log_info(logger,
             "##%d - WRITE_BLOCK (CoW): Bloque Lógico %d, Bloque Físico Actual %d (links=%ld)",
             query_id, bloque_idx, nro_bloque_fisico_actual, links);

    int nro_bloque_nuevo = reservar_bloque_fisico(fs);
    if (nro_bloque_nuevo == -1) {
        log_error(logger, "##%d - WRITE_BLOCK: espacio insuficiente para CoW", query_id);
        pthread_mutex_unlock(&mutex_metadata);
        return -4; // espacio insuficiente
    }

    log_info(logger,
             "##%d - Bloque Físico Reservado - Número de Bloque: %d",
             query_id, nro_bloque_nuevo);

    // Bloquear ambos bloques físicos en orden global para evitar deadlocks
    int first  = (nro_bloque_fisico_actual < nro_bloque_nuevo)
                   ? nro_bloque_fisico_actual
                   : nro_bloque_nuevo;
    int second = (nro_bloque_fisico_actual < nro_bloque_nuevo)
                   ? nro_bloque_nuevo
                   : nro_bloque_fisico_actual;

    pthread_mutex_lock(&mutexes_bloques_fisicos[first]);
    pthread_mutex_lock(&mutexes_bloques_fisicos[second]);

    char path_nuevo[512];
    snprintf(path_nuevo, sizeof(path_nuevo),
             "%s/physical_blocks/block%04d.dat",
             punto_montaje, nro_bloque_nuevo);

    FILE* src = fopen(path_fisico_actual, "rb");
    if (!src) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: fopen src falló %s (%s)",
                  query_id, path_fisico_actual, strerror(errno));
        pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
        liberar_bloque_fisico(fs, nro_bloque_nuevo);
        pthread_mutex_unlock(&mutex_metadata);
        return -5;
    }

    FILE* dst = fopen(path_nuevo, "w+b");
    if (!dst) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: fopen dst falló %s (%s)",
                  query_id, path_nuevo, strerror(errno));
        fclose(src);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
        liberar_bloque_fisico(fs, nro_bloque_nuevo);
        pthread_mutex_unlock(&mutex_metadata);
        return -5;
    }

    char* copy_buf = malloc(block_size);
    if (!copy_buf) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: sin memoria para buffer de copia",
                  query_id);
        fclose(src);
        fclose(dst);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
        liberar_bloque_fisico(fs, nro_bloque_nuevo);
        pthread_mutex_unlock(&mutex_metadata);
        return -6;
    }

    // Retardo de acceso para leer el bloque original
    usleep(retardo_aceso_bloque * 1000);

    size_t r = fread(copy_buf, 1, block_size, src);
    if (r != (size_t)block_size && ferror(src)) {
        log_warning(logger,
                    "##%d - WRITE_BLOCK: fread parcial en src %s (leídos=%zu)",
                    query_id, path_fisico_actual, r);
    }

    fseek(dst, 0, SEEK_SET);
    fwrite(copy_buf, 1, r, dst);

    // Retardo de acceso para escribir el bloque nuevo
    usleep(retardo_aceso_bloque * 1000);

    fseek(dst, 0, SEEK_SET);
    size_t w = fwrite(buffer, 1, (size_t)tamanio_escritura, dst);
    fflush(dst);

    free(copy_buf);
    fclose(src);
    fclose(dst);

    if (w != (size_t)tamanio_escritura) {
        log_error(logger,
                  "##%d - WRITE_BLOCK: fwrite parcial en nuevo bloque %d (escrito=%zu, esperado=%d)",
                  query_id, nro_bloque_nuevo, w, tamanio_escritura);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
        pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
        liberar_bloque_fisico(fs, nro_bloque_nuevo);
        pthread_mutex_unlock(&mutex_metadata);
        return -5;
    }

    // 2.1) Actualizar metadata en memoria
    meta->block_numbers[bloque_idx] = nro_bloque_nuevo;

    // 2.2) (Opcional pero prolijo) Actualizar el hardlink lógico
    char* path_logico = string_from_format(
        "%s/files/%s/%s/logical_blocks/%06d.dat",
        punto_montaje, file, tag, bloque_idx);

    char* path_fisico_nuevo = string_from_format(
        "%s/physical_blocks/block%04d.dat",
        punto_montaje, nro_bloque_nuevo);

    if (path_logico && path_fisico_nuevo) {
        unlink(path_logico); // ignoramos error, puede no existir
        if (link(path_fisico_nuevo, path_logico) != 0) {
            log_warning(logger,
                        "##%d - WRITE_BLOCK (CoW): no se pudo actualizar hardlink lógico %s -> %s (%s)",
                        query_id, path_logico, path_fisico_nuevo, strerror(errno));
        }
    }
    free(path_logico);
    free(path_fisico_nuevo);

    log_info(logger,
             "##%d - WRITE_BLOCK (CoW) completado %s:%s - Bloque Lógico: %d - Nuevo Físico: %d",
             query_id, file, tag, bloque_idx, nro_bloque_nuevo);

    pthread_mutex_unlock(&mutexes_bloques_fisicos[second]);
    pthread_mutex_unlock(&mutexes_bloques_fisicos[first]);
    pthread_mutex_unlock(&mutex_metadata);

    return 0;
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
// void achicar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger) {
//     uint32_t bloques_actuales = meta->block_count;
//     uint32_t bloques_nuevos = (nuevo_tamanio + block_size - 1) / block_size;
//     if (nuevo_tamanio == 0) bloques_nuevos = 0; // Caso especial para tamaño 0

//     if (bloques_nuevos >= bloques_actuales) return;

//     // 1. Eliminar los hard links y verificar si se pueden liberar los bloques físicos
//     for (uint32_t i = bloques_nuevos; i < bloques_actuales; i++) {
//         int nro_bloque_fisico = meta->block_numbers[i];

//         // Path al bloque lógico que vamos a borrar
//         char* path_bloque_logico = string_from_format("%s/files/%s/%s/logical_blocks/%06u.dat",
//                                                       punto_montaje, meta->file_name, meta->tag_name, i);

//         // Path al bloque físico para chequear sus links
//         char* path_bloque_fisico = string_from_format("%s/physical_blocks/block%04d.dat",
//                                                        punto_montaje, nro_bloque_fisico);

//         // Borramos el hard link
//         if (unlink(path_bloque_logico) == 0) {
//             log_info(logger, "## %d - Hard Link Eliminado: %s:%s - bloque lógico %u al bloque físico %d",
//                      query_id, meta->file_name, meta->tag_name, i, nro_bloque_fisico);

//             // Verificamos si el bloque físico quedó sin referencias (solo queda la de physical_blocks)
//             if (obtener_link_count(path_bloque_fisico) <= 1) {
//                 pthread_mutex_lock(&mutex_bitmap);
//                 bitarray_clean_bit(fs->bitmap, nro_bloque_fisico);
//                 msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
//                 pthread_mutex_unlock(&mutex_bitmap);

//                 log_info(logger, "## %d - Bloque Físico Liberado: %d", query_id, nro_bloque_fisico);
//                 // Aquí también deberías eliminar la entrada del hash en blocks_hash_index.config
//             }
//         } else {
//             log_warning(logger, "## %d - TRUNCATE (achicar): No se pudo eliminar el hard link %s", query_id, path_bloque_logico);
//         }

//         free(path_bloque_logico);
//         free(path_bloque_fisico);
//     }


void achicar_file_tag(t_file_tag_metadata* meta, int nuevo_tamanio, int query_id, t_log* logger) {
    int bloques_actuales = meta->block_count;
    int bloques_nuevos = (nuevo_tamanio + block_size - 1) / block_size;
    
    if (nuevo_tamanio == 0) bloques_nuevos = 0;

    if (bloques_nuevos >= bloques_actuales) return;

    // 1. eliminar los hard links y verificar si se pueden liberar los bloques fisicos
    for (int i = bloques_nuevos; i < bloques_actuales; i++) {
        int nro_bloque_fisico = meta->block_numbers[i];

        char* path_bloque_logico = string_from_format("%s/files/%s/%s/logical_blocks/%06u.dat",punto_montaje, meta->file_name, meta->tag_name, i);
        char* path_bloque_fisico = string_from_format("%s/physical_blocks/block%04d.dat",punto_montaje, nro_bloque_fisico);

        // eliminamos el hard link
        if (unlink(path_bloque_logico) == 0) {
            log_info(logger, "## %d - hard link eliminado: %s:%s - bloque logico %u al bloque fisico %d",query_id, meta->file_name, meta->tag_name, i, nro_bloque_fisico);

            // verificamos si el bloque fisico quedo sin referencias (solo queda la de physical_blocks)
            if (obtener_link_count(path_bloque_fisico) <= 1) {
                
                // 1. liberar en el bitmap (protegido por mutex_bitmap interno a liberar_bloque_fisico)
                liberar_bloque_fisico(fs, nro_bloque_fisico); // esta funcion ya usa mutex_bitmap
                log_info(logger, "##%d Bloque Físico Liberado Número de Bloque: %d", query_id, nro_bloque_fisico);

                // 2. eliminar del indice de hashes (protegido por mutex_hash_index)
                pthread_mutex_lock(&mutex_hash_index); 
                blocks_hash_index_remove_entry_for_block(punto_montaje, nro_bloque_fisico, logger); 
                pthread_mutex_unlock(&mutex_hash_index); 
            }
        } else {
            log_warning(logger, "## %d - truncate (achicar): no se pudo eliminar el hard link %s", query_id, path_bloque_logico);
        }

        free(path_bloque_logico);
        free(path_bloque_fisico);
    }

    // 2. actualizar la metadata (la salvamos en handle_truncate, pero actualizamos la estructura en memoria aqui)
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

        
        char* lcopy = strdup(line);    // 1. Hacemos una copia de la línea
        string_trim_right(lcopy);      // 2. Le sacamos los espacios/newlines de la derecha
        string_trim_left(lcopy);       // 3. Le sacamos los espacios de la izquierda 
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