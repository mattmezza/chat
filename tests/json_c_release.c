#include <json-c/json.h>
#include <stdint.h>
#include <stdio.h>

static uintptr_t watched[3];

void __real_free(void *pointer);
void __wrap_free(void *pointer)
{
    for (unsigned i = 0; i < sizeof(watched) / sizeof(*watched); ++i) {
        if (watched[i] == (uintptr_t)pointer)
            watched[i] = 0;
    }
    __real_free(pointer);
}

int main(void)
{
    struct json_object *root = json_object_new_object();
    struct json_object *list = json_object_new_array();
    struct json_object *entry = json_object_new_object();
    if (!root || !list || !entry ||
        json_object_object_add(root, "messages", list) != 0 ||
        json_object_array_add(list, entry) != 0)
        return 1;
    watched[0] = (uintptr_t)root;
    watched[1] = (uintptr_t)list;
    watched[2] = (uintptr_t)entry;
    json_object_put(root);
    if (watched[0] || watched[1] || watched[2]) {
        fputs("json-c release build did not free nested response objects\n", stderr);
        return 1;
    }
    return 0;
}
