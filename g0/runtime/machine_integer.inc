/* Hardware-width operations. The same checked cases cover signed/unsigned
   registers; larger language integers retain fixed-size multiword arithmetic. */
#define Y_MACHINE_BINARY_CASES \
    case FS_ADD: overflow = __builtin_add_overflow(x, z, &result); break; \
    case FS_SUB: overflow = __builtin_sub_overflow(x, z, &result); break; \
    case FS_MUL: overflow = __builtin_mul_overflow(x, z, &result); break

static uint64_t machine_magnitude(YInt *value) {
    return (uint64_t)value->words[0] | ((uint64_t)value->words[1] << 32);
}
static int64_t machine_signed(YInt *value) {
    uint64_t magnitude = machine_magnitude(value);
    return value->negative ? -1 - (int64_t)(magnitude - 1) : (int64_t)magnitude;
}
static bool machine_arithmetic(Y *y, const char *op, YValue *a, YValue *b,
                               YType *type, YLoc loc, YValue *out) {
#if defined(__GNUC__) || defined(__clang__)
    if (type->bits != 64 || a->type->kind != Y_INT || b->type->kind != Y_INT ||
        a->type->bits > 64 || b->type->bits > 64) return false;
    unsigned char code = scalar_opcode(op); bool overflow = false;
    uint64_t magnitude; bool negative = false;
    if (type->sign) {
        int64_t x = machine_signed(&a->integer), z = machine_signed(&b->integer), result;
        switch (code) {
        Y_MACHINE_BINARY_CASES;
        case FS_DIV: case FS_MOD:
            if (!z) y_fail(y, loc, "division by zero");
            if (x == INT64_MIN && z == -1) {
                overflow = code == FS_DIV; result = code == FS_DIV ? INT64_MIN : 0;
            } else result = code == FS_DIV ? x / z : x % z;
            break;
        case FS_AND: result = x & z; break; case FS_OR: result = x | z; break;
        case FS_XOR: result = x ^ z; break;
        case FS_SHL:
            if (z < 0 || z >= 64 || x < 0 || (uint64_t)x > ((uint64_t)INT64_MAX >> (unsigned)z))
                y_fail(y, loc, "invalid shift count or left shift overflow");
            result = (int64_t)((uint64_t)x << (unsigned)z); break;
        case FS_SHR:
            if (z < 0 || z >= 64) y_fail(y, loc, "invalid shift count");
            result = x >= 0 ? x >> (unsigned)z : -1 - (int64_t)((uint64_t)(-(x + 1)) >> (unsigned)z);
            break;
        default: return false;
        }
        negative = result < 0;
        magnitude = negative ? (uint64_t)(-(result + 1)) + 1 : (uint64_t)result;
    } else {
        uint64_t x = machine_magnitude(&a->integer), z = machine_magnitude(&b->integer), result;
        switch (code) {
        Y_MACHINE_BINARY_CASES;
        case FS_DIV: case FS_MOD:
            if (!z) y_fail(y, loc, "division by zero");
            result = code == FS_DIV ? x / z : x % z; break;
        case FS_AND: result = x & z; break; case FS_OR: result = x | z; break;
        case FS_XOR: result = x ^ z; break;
        case FS_SHL:
            if (z >= 64 || x > (UINT64_MAX >> (unsigned)z))
                y_fail(y, loc, "invalid shift count or left shift overflow");
            result = x << (unsigned)z; break;
        case FS_SHR:
            if (z >= 64) y_fail(y, loc, "invalid shift count");
            result = x >> (unsigned)z; break;
        default: return false;
        }
        magnitude = result;
    }
    if (overflow && (y->native_checks & Y_CHECK_OVERFLOW))
        y_fail(y, loc, "integer overflow or conversion outside target range");
    *out = (YValue){0}; out->type = type; out->integer.negative = negative;
    out->integer.words[0] = (uint32_t)magnitude;
    out->integer.words[1] = (uint32_t)(magnitude >> 32);
    return true;
#else
    (void)y; (void)op; (void)a; (void)b; (void)type; (void)loc; (void)out;
    return false;
#endif
}
#undef Y_MACHINE_BINARY_CASES
