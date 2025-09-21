#include "storage.h"
#include "structs.h"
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

extern char* punto_montaje;
extern t_log* logger;
int cant_bloques;
extern bool fresh_start;
extern int block_size;

int mkdir_si_no_existe(const char* dir) {
    if (mkdir(dir, 0777) == -1 && errno != EEXIST) return -1;
    return 0;
}

bool montar_o_formatear_fs(void) {
    
    char* dir_phys  = string_from_format("%s/physical_blocks", punto_montaje);
    char* dir_files = string_from_format("%s/files", punto_montaje);
    if (mkdir_si_no_existe(dir_phys) == -1 || mkdir_si_no_existe(dir_files) == -1) {
        log_error(logger, "No pude crear dirs mappeo");
        free(dir_phys); free(dir_files);
        return false;
    }

    // 2) bitmap.bin (tamaño ceil(cant_bloques/8))
    char* path_bitmap = string_from_format("%s/bitmap.bin", punto_montaje);
    int fd_bm = open(path_bitmap, O_RDWR | O_CREAT, 0666);
    if (fd_bm < 0) { log_error(logger, "No pude abrir %s", path_bitmap); goto FAIL; }
    size_t bytes_bitmap = (cant_bloques + 7) / 8;
    if (ftruncate(fd_bm, bytes_bitmap) == -1) { log_error(logger, "ftruncate bitmap"); goto FAIL; }

    // Si fresh, limpiar y reservar bit 0
    if (fresh_start) {
        // escribir ceros
        void* zeros = calloc(1, bytes_bitmap);
        if (!zeros) { log_error(logger, "calloc bitmap"); goto FAIL; }
        if (write(fd_bm, zeros, bytes_bitmap) != (ssize_t)bytes_bitmap) { free(zeros); goto FAIL; }
        free(zeros);
        // setear bit 0 a 1 (bloque 0 reservado)
        lseek(fd_bm, 0, SEEK_SET);
        unsigned char b0 = 0x01; // LSB_FIRST -> bit0
        if (write(fd_bm, &b0, 1) != 1) goto FAIL;
    }
    close(fd_bm);

    // 3) physical_blocks: crear N archivos de tamaño BLOCK_SIZE
    for (int i = 0; i < cant_bloques; i++) {
        char* path_block = string_from_format("%s/block%04d.dat", dir_phys, i);
        int fd = open(path_block, O_RDWR | O_CREAT, 0666);
        if (fd < 0) { log_error(logger, "No pude crear %s", path_block); free(path_block); goto FAIL2; }
        if (ftruncate(fd, block_size) == -1) { log_error(logger, "ftruncate %s", path_block); close(fd); free(path_block); goto FAIL2; }
        close(fd);
        free(path_block);
    }

    // 4) blocks_hash_index.config
    char* path_hash = string_from_format("%s/blocks_hash_index.config", punto_montaje);
    FILE* fhash = fopen(path_hash, fresh_start ? "w" : "a+");
    if (!fhash) { log_error(logger, "No pude abrir %s", path_hash); goto FAIL2; }
    fclose(fhash);

    // 5) initial_file/mappeo si fresh
    if (fresh_start) {
        char* dir_file          = string_from_format("%s/files/initial_file", punto_montaje);
        char* dir_tag           = string_from_format("%s/mappeo", dir_file);
        char* dir_logical       = string_from_format("%s/logical_blocks", dir_tag);
        mkdir_si_no_existe(dir_file);
        mkdir_si_no_existe(dir_tag);
        mkdir_si_no_existe(dir_logical);

        // metadata.config
        char* path_meta = string_from_format("%s/metadata.config", dir_tag);
        FILE* fmeta = fopen(path_meta, "w");
        if (!fmeta){ 
            log_error(logger, "No pude crear %s", path_meta); free(path_meta); goto INIT_FAIL; 
            }
    
        fprintf(fmeta, "TAMANO=%d\nBLOCKS=[0]\nESTADO=COMMITED\n", block_size);
        fclose(fmeta);
        free(path_meta);

        // hard link lógico 000000 -> físico block0000
        char* path_logical = string_from_format("%s/000000.dat", dir_logical);
        char* path_phys0   = string_from_format("%s/block%04d.dat", dir_phys, 0);
        // llenar block0 con '0'
        int fd0 = open(path_phys0, O_WRONLY);
        if (fd0 >= 0) {
            // escribir '0' * BLOCK_SIZE
            for (int i = 0; i < block_size; i++) write(fd0, "0", 1);
            close(fd0);
        }
        // crear hard link
        link(path_phys0, path_logical);

        // (opcional) agregar MD5 de block0 al índice (si ya lo tenés implementado)

        free(path_logical); free(path_phys0);
    INIT_FAIL:
        free(dir_file); free(dir_tag); free(dir_logical);
        log_info(logger, "FS formateado (fresh start)");
    } else {
        log_info(logger, "FS montado (datos existentes)");
    }

    free(dir_phys); free(dir_files); free(path_bitmap); free(path_hash);
    return true;

FAIL:
    if (fd_bm >= 0) close(fd_bm);
FAIL2:
    free(dir_phys); free(dir_files); free(path_bitmap); free(path_hash);
    return false;
}

int setear_o_usar_fs(t_log* logger, char* punto_montaje, bool fresh_start, int fs_size, int block_size) {
    if (!logger || !punto_montaje || fs_size <= 0 || block_size <= 0) {
        if (logger) log_error(logger, "Parámetros inválidos en setear_o_usar_fs");
        return -1;
    }

    cant_bloques = fs_size / block_size;
    if (cant_bloques <= 0) {
        log_error(logger, "FS inválido: fs_size=%d, block_size=%d", fs_size, block_size);
        return -2;
    }

    // Paths principales (char*)
    char* dir_blocks   = string_from_format("%s/physical_blocks",             punto_montaje);
    char* dir_files    = string_from_format("%s/files",                       punto_montaje);
    char* path_bitmap  = string_from_format("%s/bitmap.bin",                  punto_montaje);
    char* path_hashidx = string_from_format("%s/blocks_hash_index.config",    punto_montaje);

    if (fresh_start) {
        // Limpiar lo anterior (no toca superblock.cfg)
        char* cmd_rm = string_from_format(
            "rm -rf '%s/physical_blocks' '%s/files' '%s/bitmap.bin' '%s/blocks_hash_index.config'",
            punto_montaje, punto_montaje, punto_montaje, punto_montaje
        );
        system(cmd_rm);
        free(cmd_rm);

        // Crear carpetas base (mkdir -p)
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
            return -99;
        }
        free(cmd_mk_blocks); 
        free(cmd_mk_files);

        // bitmap.bin (mmap + bitarray real)
        int bytes_bitmap = (cant_bloques + 7) / 8;
        int bfd = open(path_bitmap, O_CREAT | O_TRUNC | O_RDWR, 0644);
        if (bfd < 0) {
            log_error(logger, "bitmap: open: %s", strerror(errno));
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx);
            return -99;
        }
        if (ftruncate(bfd, bytes_bitmap) != 0) {
            log_error(logger, "bitmap: ftruncate: %s", strerror(errno));
            close(bfd);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx);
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
            return -99;
        }
        t_bitarray* bm = bitarray_create_with_mode((char*)mappeo, bytes_bitmap, LSB_FIRST);
        for (int i = 0; i < cant_bloques; i++) bitarray_clean_bit(bm, i); // todo libre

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
                return -99;
            }
            if (i == 0) { // llenar block0000 con 0x00 reales (inline, sin helper)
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
                    return -99;
                }
            }
            close(fd);
            free(path_b);
        }

        // Reservar bit 0 (bloque físico 0 ocupado) y cerrar bitmap
        bitarray_set_bit(bm, 0);
        msync(bm->bitarray, bm->size, MS_SYNC);
        bitarray_destroy(bm);
        munmap(mappeo, bytes_bitmap);
        close(bfd);

        // initial_file:BASE + logical_blocks/000000.dat (hard link → block0000)
        char* dir_file = string_from_format("%s/initial_file",   dir_files);
        char* dir_tag  = string_from_format("%s/BASE",           dir_file);
        char* dir_logs = string_from_format("%s/logical_blocks", dir_tag);
        char* cmd_mk_f = string_from_format("mkdir -p '%s'", dir_logs);
        if (system(cmd_mk_f) != 0) {
            log_error(logger, "No pude crear initial_file:BASE");
            free(cmd_mk_f); free(dir_file); free(dir_tag); free(dir_logs);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx);
            return -99;
        }
        free(cmd_mk_f);

        char* log0 = string_from_format("%s/000000.dat", dir_logs);
        char* fis0 = string_from_format("%s/block%04d.dat", dir_blocks, 0);
        unlink(log0);
        if (link(fis0, log0) != 0) {
            log_error(logger, "link inicial (hard link): %s", strerror(errno));
            free(dir_file); free(dir_tag); free(dir_logs); free(log0); free(fis0);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx);
            return -99;
        }

        // metadata.cfg
        char* meta = string_from_format("%s/metadata.cfg", dir_tag);
        FILE* f = fopen(meta, "w");
        if (!f) {
            log_error(logger, "metadata: %s", strerror(errno));
            free(dir_file); free(dir_tag); free(dir_logs); free(log0); free(fis0); free(meta);
            free(dir_blocks); free(dir_files); free(path_bitmap); free(path_hashidx);
            return -99;
        }
        fprintf(f, "TAMANO=%d\n", block_size);
        fprintf(f, "ESTADO=WORK_IN_PROGRESS\n");
        fprintf(f, "BLOQUES=0\n");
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
        // Validaciones mínimas (usar lo existente)
        struct stat st;
        if (stat(dir_blocks, &st) != 0 || !S_ISDIR(st.st_mode)) {
            log_error(logger, "Falta carpeta: %s", dir_blocks);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx);
            return -99;
        }
        if (stat(dir_files, &st) != 0 || !S_ISDIR(st.st_mode)) {
            log_error(logger, "Falta carpeta: %s", dir_files);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx);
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
            return -99;
        }
        off_t bsz = lseek(bfd, 0, SEEK_END);
        close(bfd);
        if (bsz != bytes_bitmap) {
            log_error(logger, "bitmap.bin con tamaño incorrecto (esperado %d, real %ld)", bytes_bitmap, (long)bsz);
            free(dir_blocks); 
            free(dir_files); 
            free(path_bitmap); 
            free(path_hashidx);
            return -99;
        }

        log_info(logger, "FS existente OK. Bloques=%d, BlockSize=%d", cant_bloques, block_size);
    }

    // liberar paths
    free(dir_blocks); 
    free(dir_files); 
    free(path_bitmap); 
    free(path_hashidx);
    return 0;
}

int reservar_bloque_fisico(t_storage_fs* fs) {
    for (int i = 0; i < fs->block_count; i++) {
        if (!bitarray_test_bit(fs->bitmap, i)) {
            bitarray_set_bit(fs->bitmap, i);
            msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
            return i;
        }
    }
    return -1;
}

void liberar_bloque_fisico(t_storage_fs* fs, int bloque) {
    bitarray_clean_bit(fs->bitmap, bloque);
    msync(fs->bitmap->bitarray, fs->bitmap->size, MS_SYNC);
}

int crear_logical_block(t_storage_fs* fs, const char* logical_path, int bloque_fisico) {
    char physical_path[512];
    snprintf(physical_path, sizeof(physical_path), "%s/block%04d.dat", fs->physical_blocks_dir, bloque_fisico);
    unlink(logical_path);
    return link(physical_path, logical_path);
}

int eliminar_logical_block(const char* logical_path) {
    return unlink(logical_path);
}

int actualizar_metadata_config(const char* path_metadata, int nuevo_tamanio, const char* blocks_str) {
    t_config* meta = config_create((char*)path_metadata);
    if (!meta) return -1;
    config_set_value(meta, "TAMANO", string_itoa(nuevo_tamanio));
    config_set_value(meta, "BLOCKS", (char*)blocks_str);
    config_save(meta);
    config_destroy(meta);
    return 0;
}

char* recibir_string_desde_lista(t_list* valores, int idx) {
    return strdup((char*)list_get(valores, idx));
}
int recibir_int_desde_lista(t_list* valores, int idx) {
    int valor;
    memcpy(&valor, list_get(valores, idx), sizeof(int));
    return valor;
}

// Auxiliar para obtener el path de metadata de un File:Tag
char* path_metadata(const char* file, const char* tag) {
    return string_from_format("%s/fs/files/%s/%s/metadata.cfg", punto_montaje, file, tag);
}

// Auxiliar para crear el directorio de un File:Tag 
void crear_directorio_file_tag(const char* file, const char* tag) {
    char* dir_file = string_from_format("%s/fs/files/%s", punto_montaje, file);
    char* dir_tag  = string_from_format("%s/%s", dir_file, tag);
    mkdir_si_no_existe(dir_file);
    mkdir_si_no_existe(dir_tag);
    free(dir_file);
    free(dir_tag);
}

// Asignar bloques físicos a un File:Tag para alcanzar el nuevo tamaño
void asignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, uint32_t block_size, t_bitarray* bitmap, uint32_t total_blocks) {
    uint32_t nuevos_bloques = (nuevo_tamanio + block_size - 1) / block_size;
    if (nuevos_bloques <= meta->block_count) return;

    meta->block_numbers = realloc(meta->block_numbers, sizeof(int) * nuevos_bloques);
    for (uint32_t i = meta->block_count; i < nuevos_bloques; ++i) {
        int bloque = -1;
        for (uint32_t j = 0; j < total_blocks; ++j) {
            if (!bitarray_test_bit(bitmap, j)) {
                bloque = j;
                bitarray_set_bit(bitmap, j);
                break;
            }
        }
        meta->block_numbers[i] = bloque;
        // Si no hay más bloques libres, deberías manejar el error
    }
    meta->block_count = nuevos_bloques;
}

// Desasignar bloques físicos sobrantes de un File:Tag
void desasignar_bloques_logicos(t_file_tag_metadata* meta, uint32_t nuevo_tamanio, t_bitarray* bitmap, uint32_t block_size) {
    uint32_t nuevos_bloques = (nuevo_tamanio + block_size - 1) / block_size;
    if (nuevos_bloques >= meta->block_count) return;

    for (uint32_t i = nuevos_bloques; i < meta->block_count; ++i) {
        int bloque = meta->block_numbers[i];
        bitarray_clean_bit(bitmap, bloque);
    }
    meta->block_count = nuevos_bloques;
    meta->block_numbers = realloc(meta->block_numbers, sizeof(int) * nuevos_bloques);
}

// Copiar los bloques físicos de un File:Tag a otro (TAG/clonado)
void copiar_bloques_file_tag(const char* src_file, const char* src_tag, const char* dst_file, const char* dst_tag, t_file_tag_metadata* meta_src, t_file_tag_metadata* meta_dst, uint32_t block_size) {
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
void read_block_file_tag(const char* file, const char* tag, int base_direccion, int tamanio_lectura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size) {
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
}

// Escribir datos en un bloque físico de un File:Tag
void write_block_file_tag(const char* file, const char* tag, int base_direccion, int tamanio_escritura, char* buffer, t_file_tag_metadata* meta, uint32_t block_size) {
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
}
