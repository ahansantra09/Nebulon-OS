
#include "memory.h"

#include <stdio.h>
#include <stdlib.h>


typedef struct MEMORY_NODE
{
    void *ptr;

    size_t size;

    const char *file;

    int line;

    struct MEMORY_NODE *next;

} MEMORY_NODE;



static MEMORY_NODE *head = NULL;



void *
nbm_malloc(
    size_t size,
    const char *file,
    int line
)
{
    void *ptr = malloc(size);


    if(ptr == NULL)
        return NULL;


    MEMORY_NODE *node =
        malloc(sizeof(MEMORY_NODE));


    node->ptr = ptr;
    node->size = size;
    node->file = file;
    node->line = line;


    node->next = head;
    head = node;


    return ptr;
}



void
nbm_free(
    void *ptr
)
{
    if(ptr == NULL)
        return;


    MEMORY_NODE **current =
        &head;


    while(*current)
    {
        if((*current)->ptr == ptr)
        {
            MEMORY_NODE *dead =
                *current;


            *current =
                dead->next;


            free(dead);

            free(ptr);

            return;
        }


        current =
            &(*current)->next;
    }


    printf(
        "WARNING: freeing unknown pointer %p\n",
        ptr
    );
}



void
nbm_memory_report(void)
{
    MEMORY_NODE *node = head;


    if(node == NULL)
    {
        printf(
            "NO MEMORY LEAKS\n"
        );

        return;
    }


    printf(
        "\nMEMORY LEAKS:\n"
    );


    while(node)
    {
        printf(
            "%zu bytes at %s:%d\n",
            node->size,
            node->file,
            node->line
        );


        node=node->next;
    }
}
