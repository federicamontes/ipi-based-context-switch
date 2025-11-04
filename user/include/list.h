#ifndef INT_LIST_H
#define INT_LIST_H

#include <stdlib.h>
#include <stdio.h>

/* Simple dynamic list of integers */
typedef struct {
    unsigned long *data;  // pointer to the array
    size_t size;          // number of elements currently in the list
    size_t capacity;      // allocated size
} int_list_t;

#define INT_LIST_CAPACITY(list_ptr) ((list_ptr)->capacity)

#define INT_LIST_PRINT(list_ptr) do {                  \
    printf("[");                                       \
    for (size_t i = 0; i < (list_ptr)->size; i++) {   \
        printf("%d", (list_ptr)->data[i]);            \
        if (i + 1 < (list_ptr)->size) printf(", ");   \
    }                                                 \
    printf("]\n");                                    \
} while(0)


/* Initialize the list */
static inline void int_list_init(int_list_t *list, size_t initial_capacity) {
    list->data = malloc(sizeof(unsigned long) * initial_capacity);
    if (!list->data) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    list->size = 0;
    list->capacity = initial_capacity;
}

/* Free the list memory */
static inline void int_list_free(int_list_t *list) {
    free(list->data);
    list->data = NULL;
    list->size = 0;
    list->capacity = 0;
}

/* Append a value to the list */
static inline void int_list_append(int_list_t *list, unsigned long value) {
    if (list->size == list->capacity) {
        list->capacity *= 2;
        unsigned long *tmp = realloc(list->data, sizeof(unsigned long) * list->capacity);
        if (!tmp) {
            perror("realloc");
            exit(EXIT_FAILURE);
        }
        list->data = tmp;
    }
    list->data[list->size++] = value;
}

/* Access an element by index */
static inline unsigned long int_list_get(int_list_t *list, size_t index) {
    if (index >= list->size) {
        fprintf(stderr, "Index out of bounds\n");
        exit(EXIT_FAILURE);
    }
    return list->data[index];
}

/* Remove last element */
static inline void int_list_pop(int_list_t *list) {
    if (list->size > 0) list->size--;
}

#endif
