#include <kernel/acpi/namespace.h>

#include "../internal/interpreter.h"
#include "../internal/opcodes.h"
#include "../internal/stream.h"
#include "../internal/parser.h"
#include "../internal/debug.h"

static bool aml_is_binop_op(enum aml_opcode op) {
    switch(op) {
        case AddOp:        return true;
        case SubtractOp:   return true;
        case ShiftLeftOp:  return true;
        case ShiftRightOp: return true;
        case AndOp:        return true;
        case OrOp:         return true;
        case XorOp:        return true;
        default:           return false;
    }
}

static bool aml_is_logic_op(enum aml_opcode op) {
    switch(op) {
        case LEqualOp:        return true;
        case LNotEqualOp:     return true;
        case LLessOp:         return true;
        case LLessEqualOp:    return true;
        case LGreaterOp:      return true;
        case LGreaterEqualOp: return true;
        case LandOp:          return true;
        case LorOp:           return true;
        default:              return false;
    }
}

static bool aml_is_unary_op(enum aml_opcode op) {
    switch(op) {
        case NotOp:       return true;
        case IncrementOp: return true;
        case DecrementOp: return true;
        default:          return false;
    }
}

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

static bool aml_eval_unary_op(aml_exec_ctx_t *ctx, aml_stream_t *s, enum aml_opcode op, aml_object_t *out) {
    aml_stream_consume_opcode(s);

    aml_object_t operand = {0};
    if (!aml_eval_term(ctx, s, &operand)) {
        return false;
    }

    uint64_t val = 0;
    if (!aml_parse_obj_to_u64(&operand, &val)) {
        return false;
    }

    uint64_t res = 0;
    switch (op) {
        case NotOp:       res = ~val; break;
        case IncrementOp: res = val + 1; break;
        case DecrementOp: res = val - 1; break;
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

static bool aml_eval_logic_op(aml_exec_ctx_t *ctx, aml_stream_t *s, enum aml_opcode op, aml_object_t *out) {
    aml_stream_consume_opcode(s);

    aml_object_t lhs = {0}, rhs = {0};
    if (!aml_eval_term(ctx, s, &lhs) || !aml_eval_term(ctx, s, &rhs)) {
        return false;
    }

    uint64_t a = 0, b = 0;
    if (!aml_parse_obj_to_u64(&lhs, &a) || !aml_parse_obj_to_u64(&rhs, &b)) {
        return false;
    }

    bool res = false;
    switch (op) {
        case LEqualOp:        res = (a == b); break;
        case LNotEqualOp:     res = (a != b); break;
        case LLessOp:         res = (a < b);  break;
        case LLessEqualOp:    res = (a <= b); break;
        case LGreaterOp:      res = (a > b);  break;
        case LGreaterEqualOp: res = (a >= b); break;
        case LandOp:          res = (a != 0 && b != 0); break;
        case LorOp:           res = (a != 0 || b != 0); break;
        default: return false;
    }

    out->type = AML_OBJ_TYPE_INTEGER;
    out->integer = res ? 0xFFFFFFFFFFFFFFFFULL : 0;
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
        if(!result) aml_debug("term: Fail to parse object: %#02x (%s)\n", op, aml_opcode_to_string(op));
        return result;
    }

    if (aml_is_binop_op(op)) {
        result = aml_eval_binop(ctx, s, op, out);
        if(!result) aml_debug("term: Fail to eval binop: %#02x (%s)\n", op, aml_opcode_to_string(op));
        return result;
    }

    if (aml_is_logic_op(op)) {
        result = aml_eval_logic_op(ctx, s, op, out);
        if (!result) aml_debug("term: Fail to eval logic op: %#02x (%s)\n", op, aml_opcode_to_string(op));
        return result;
    }

    if (aml_is_unary_op(op)) {
        result = aml_eval_unary_op(ctx, s, op, out);
        if (!result) aml_debug("term: Fail to eval unary op: %#02x (%s)\n", op, aml_opcode_to_string(op));
        return result;
    }

    if (op >= Local0Op && op <= Arg6Op) {
        aml_object_t *target = aml_resolve_target(ctx, s);
        if (!target) {
            aml_debug("term: Fail to resolve target: %#02x (%s)\n", op, aml_opcode_to_string(op));
            return false;
        }

        return aml_clone_object(target, out);
    }

    char path[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, path, sizeof(path))) {
        aml_debug("term: Fail to parse name string\n");
        return false;
    }

    aml_node_t *node = aml_namespace_lookup(ctx->scope, path);
    if (!node) {
        aml_debug("term: Symbol not found: %s in %s (%s)\n", path, ctx->scope->name, aml_opcode_to_string(op));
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

    return aml_clone_object(&node->object, out);
}