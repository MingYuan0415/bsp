#ifndef __ESP_HEAP_CAPS_H__
#define __ESP_HEAP_CAPS_H__

#define MALLOC_CAP_DMA (1u << 3)
#define MALLOC_CAP_SPIRAM (1u << 10)

void heap_caps_free(void *);

#endif /* __ESP_HEAP_CAPS_H__ */
