#include <lib/string.h>
#include <mm/kheap.h>

#include "../internal/interpreter.h"
#include "../internal/namespace.h"
#include "../internal/debug.h"

bool aml_ctx_track_node(aml_exec_ctx_t *ctx, aml_node_t *node) {
    if (!ctx || !node) return false;

    if (ctx->scope_nodes_count == ctx->scope_nodes_cap) {
        size_t new_cap = ctx->scope_nodes_cap ? ctx->scope_nodes_cap * 2 : 8;
        aml_node_t **new_arr = (aml_node_t **)kmalloc(new_cap * sizeof(aml_node_t *));
        if (!new_arr) return false;

        if (ctx->scope_nodes) {
            memcpy(new_arr, ctx->scope_nodes, ctx->scope_nodes_count * sizeof(aml_node_t *));
            kfree(ctx->scope_nodes);
        }

        ctx->scope_nodes = new_arr;
        ctx->scope_nodes_cap = new_cap;
    }

    ctx->scope_nodes[ctx->scope_nodes_count++] = node;
    return true;
}

void aml_ctx_cleanup(aml_exec_ctx_t *ctx) {
    if (!ctx) return;

    while (ctx->scope_nodes_count > 0) {
        ctx->scope_nodes_count--;
        aml_namespace_remove_node(ctx->scope_nodes[ctx->scope_nodes_count]);
    }

    if (ctx->scope_nodes) {
        kfree(ctx->scope_nodes);
        ctx->scope_nodes = NULL;
        ctx->scope_nodes_cap = 0;
    }

    for (size_t i = 0; i < 8; i++) {
        aml_clean_object_contents(&ctx->locals[i]);
        ctx->locals[i].type = AML_OBJ_TYPE_UNINITIALIZED;
    }
}

static bool aml_clone_object(const aml_object_t *src, aml_object_t *dst) {
    if (!src || !dst) return false;
    *dst = *src;

    switch (src->type) {
        case AML_OBJ_TYPE_BUFFER:
            if (src->buffer.length > 0 && src->buffer.data) {
                uint8_t *copy = (uint8_t *)kmalloc(src->buffer.length);
                if (!copy) {
                    dst->buffer.data = NULL;
                    dst->buffer.length = 0;
                    return false;
                }
                memcpy(copy, src->buffer.data, src->buffer.length);
                dst->buffer.data = copy;
            } else {
                dst->buffer.data = NULL;
                dst->buffer.length = 0;
            }
            return true;

        case AML_OBJ_TYPE_STRING:
            if (src->string) {
                size_t len = strlen(src->string);
                char *copy = (char *)kmalloc(len + 1);
                if (!copy) {
                    dst->string = NULL;
                    return false;
                }
                memcpy(copy, src->string, len + 1);
                dst->string = copy;
            }
            return true;

        case AML_OBJ_TYPE_PACKAGE: {
            INIT_LIST_HEAD(&dst->package.list);
            dst->package.count = 0;

            aml_object_t *elem;
            list_for_each_entry(elem, &src->package.list, node) {
                aml_object_t *copy = (aml_object_t *)kmalloc(sizeof(*copy));
                if (!copy) {
                    aml_clean_object_contents(dst);
                    return false;
                }
                if (!aml_clone_object(elem, copy)) {
                    kfree(copy);
                    aml_clean_object_contents(dst);
                    return false;
                }
                INIT_LIST_HEAD(&copy->node);
                list_add_tail(&copy->node, &dst->package.list);
                dst->package.count++;
            }
            return true;
        }

        default:
            return true;
    }
}

bool aml_eval_method(aml_node_t *method_node, aml_object_t *args, uint8_t arg_count, aml_object_t *out_result) {
    if (!method_node || method_node->object.type != AML_OBJ_TYPE_METHOD) {
        aml_debug("method: Invalid method node\n");
        return false;
    }

    aml_exec_ctx_t ctx = {0};
    ctx.scope = method_node;
    ctx.stream.start = method_node->object.method.aml_start;
    ctx.stream.curr  = method_node->object.method.aml_start;
    ctx.stream.end   = method_node->object.method.aml_start + method_node->object.method.aml_length;

    for (uint8_t i = 0; i < arg_count && i < 7; i++) {
        ctx.args[i] = args[i];
    }

    bool ok = aml_exec_block(&ctx, &ctx.stream);
    if (ok && out_result) {
        if (!aml_clone_object(&ctx.return_value, out_result)) {
            ok = false;
        }
    } else {
        aml_clean_object_contents(&ctx.return_value);
    }

    aml_ctx_cleanup(&ctx);
    return ok;
}