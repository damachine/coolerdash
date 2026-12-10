#ifndef IMAGES_H
#define IMAGES_H

#include <stddef.h>

#define IMAGE_NONCE_SIZE 33
int generate_image_nonce(char output[IMAGE_NONCE_SIZE]);
int widget_image_id_valid(const char *id);
void widget_image_path(const char *id, char *path, size_t size);

/* The proxy accepts JSON only; images are transferred in bounded chunks. */
char *shutdown_image_import_json(const char *body, size_t length, int *http_status);
char *background_image_import_json(const char *body, size_t length, int *http_status);
char *widget_image_import_json(const char *body, size_t length, int *http_status);
void image_import_cleanup(void);

#endif
