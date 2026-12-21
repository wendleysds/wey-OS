#include "../internal/interpreter.h"
#include "../internal/namespace.h"
#include "../internal/opcodes.h"
#include "../internal/stream.h"
#include "../internal/parser.h"
#include "../internal/debug.h"

aml_object_t *aml_resolve_target(aml_exec_ctx_t *ctx, aml_stream_t *s) {
    if (!aml_stream_has_bytes(s, 1)) return NULL;

    uint8_t op = *s->curr;

    if (op >= Local0Op && op <= Local7Op) {
        aml_stream_consume_u8(s, NULL);
        return &ctx->locals[op - 0x60];
    }

    if (op >= Arg0Op && op <= Arg6Op) {
        aml_stream_consume_u8(s, NULL);
        return &ctx->args[op - 0x68];
    }

    char path[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, path, sizeof(path))) return NULL;

    aml_node_t *node = aml_namespace_lookup(ctx->scope, path);
    if(!node) aml_debug("resolve_target: Symbol not found: %s\n", path);
    return node ? &node->object : NULL;
}

static bool aml_eval_binop(aml_exec_ctx_t *ctx, aml_stream_t *s, enum aml_opcode op, aml_object_t *out) {
    aml_stream_consume_opcode(s);

    aml_object_t lhs = {0}, rhs = {0};
    if (!aml_eval_term(ctx, s, &lhs) || !aml_eval_term(ctx, s, &rhs)) {
        return false;
    }

    uint64_t a;
    uint64_t b;

    if(!aml_parse_obj_to_u64(&lhs, &a)) return false;
    if(!aml_parse_obj_to_u64(&rhs, &b)) return false;

    uint64_t res = 0;

    switch (op) {
        case AddOp:        res = a + b; break;
        case SubtractOp:   res = a - b; break;
        case ShiftLeftOp:  res = (b >= 64) ? 0 : (a << b); break;
        case ShiftRightOp: res = (b >= 64) ? 0 : (a >> b); break;
        case AndOp:        res = a & b; break;
        case OrOp:         res = a | b; break;
        case XorOp:        res = a ^ b; break;
        default: return false;
    }

    out->type = AML_OBJ_TYPE_INTEGER;
    out->integer = res;

    if (!aml_stream_has_bytes(s, 1)) return false;

    if (*s->curr == ZeroOp) {
        aml_stream_consume_u8(s, NULL);
    } else {
        aml_object_t *target = aml_resolve_target(ctx, s);
        if (!target) return false;
        *target = *out;
    }

    return true;
}

bool aml_eval_term(aml_exec_ctx_t *ctx, aml_stream_t *s, aml_object_t *out) {
    if (!aml_stream_has_bytes(s, 1)) return false;

    enum aml_opcode op = aml_stream_read_opcode(s);
    bool result;

    if (opcode_is_digit(op)) {
        out->type = AML_OBJ_TYPE_INTEGER;
        result = aml_parse_integer(s, &out->integer);
        if(!result) aml_debug("term: Fail to parse integer: %#02x\n", op);
        return result;
    }

    if (op == StringPrefix || op == BufferOp || op == PackageOp || op == VarPackageOp) {
        result =  aml_parse_object(s, out);
        if(!result) aml_debug("term: Fail to parse object: %#02x\n", op);
        return result;
    }

    if (op == AddOp || op == SubtractOp || op == ShiftLeftOp ||
        op == ShiftRightOp || op == AndOp || op == OrOp || op == XorOp) {
        result = aml_eval_binop(ctx, s, op, out);
        if(!result) aml_debug("term: Fail to eval binop: %#02x\n", op);
        return result;
    }

    if (op >= Local0Op && op <= Arg6Op) {
        aml_object_t *target = aml_resolve_target(ctx, s);
        if (!target) {
            aml_debug("term: Fail to resolve target: %x\n", op);
            return false;
        }
        *out = *target;
        return true;
    }

    char path[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, path, sizeof(path))) {
        aml_debug("term: Fail to parse name string\n");
        return false;
    }

    aml_node_t *node = aml_namespace_lookup(ctx->scope, path);
    if (!node) {
        aml_debug("term: Symbol not found: %s in %s\n", path, ctx->scope->name);
        return false;
    }

    if (node->object.type == AML_OBJ_TYPE_METHOD) {
        uint8_t arg_count = node->object.method.arg_count;
        aml_object_t args[7] = {0};

        for (uint8_t i = 0; i < arg_count; i++) {
            if (!aml_eval_term(ctx, s, &args[i])) {
                aml_debug("term: Fail to eval Arg%u of %s\n", i, node->name);
                return false;
            }
        }

        if (!aml_eval_method(node, args, arg_count, out)) {
            aml_debug("term: Failed to eval method %s of %s\n", node->name, ctx->scope->name);
            return false;
        }
        return true;
    }

    *out = node->object;
    return true;
}