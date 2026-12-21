#ifndef __AML_INTERNAL_INTERPRETER_H
#define __AML_INTERNAL_INTERPRETER_H

#include <kernel/acpi/types.h>

typedef struct aml_exec_ctx {
    aml_stream_t stream;
    aml_node_t *scope;
    aml_object_t args[7];
    aml_object_t locals[8];
    aml_object_t return_value;
    bool has_returned;
    struct aml_exec_ctx *parent;

    // cleanup list
    aml_node_t **scope_nodes;
    size_t scope_nodes_count;
    size_t scope_nodes_cap;
} aml_exec_ctx_t;

bool aml_ctx_track_node(aml_exec_ctx_t *ctx, aml_node_t *node);
void aml_ctx_cleanup(aml_exec_ctx_t *ctx);
bool aml_eval_method(aml_node_t *method_node, aml_object_t *args, uint8_t arg_count, aml_object_t *out_result);
bool aml_exec_block(aml_exec_ctx_t *ctx, aml_stream_t *s);
bool aml_eval_term(aml_exec_ctx_t *ctx, aml_stream_t *s, aml_object_t *out);

aml_object_t *aml_resolve_target(aml_exec_ctx_t *ctx, aml_stream_t *s);

#endif // __AML_INTERNAL_INTERPRETER_H