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
        if (!aml_clone_object(&args[i], &ctx.args[i])) {
            aml_ctx_cleanup(&ctx);
            return false;
        }
    }

    bool ok = aml_exec_block(&ctx, &ctx.stream);
    if (ok && out_result) {
        if (!aml_clone_object(&ctx.return_value, out_result)) {
            ok = false;
        }
    }

    aml_clean_object_contents(&ctx.return_value);
    aml_ctx_cleanup(&ctx);
    return ok;
}