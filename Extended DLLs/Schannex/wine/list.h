#pragma once
#include <stddef.h>
struct list { struct list *next; struct list *prev; };
static __inline void list_init(struct list *l) { l->next = l->prev = l; }
static __inline void list_add_tail(struct list *l, struct list *e)
{
	e->next = l; e->prev = l->prev; l->prev->next = e; l->prev = e;
}
#define LIST_ENTRY(elem, type, field) ((type *) ((char *) (elem) - offsetof(type, field)))
#define LIST_FOR_EACH_ENTRY(elem, list, type, field) \
	for ((elem) = LIST_ENTRY((list)->next, type, field); &(elem)->field != (list); \
		 (elem) = LIST_ENTRY((elem)->field.next, type, field))
