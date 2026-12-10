"""Load a g0x fixture through the public binary-module ABI."""

import ctypes as c
from pathlib import Path
import sys

U32 = c.c_uint32
State = c.c_void_p


class Array(c.Structure):
    _fields_ = [('data', c.c_void_p), ('shape', c.POINTER(c.c_uint64)),
                ('rank', U32), ('element', U32), ('flags', U32)]


class Payload(c.Union):
    _fields_ = [('integer', c.c_int64), ('unsigned', c.c_uint64),
                ('real', c.c_double), ('array', Array)]


class Value(c.Structure):
    _fields_ = [('kind', U32), ('payload', Payload)]


class Error(c.Structure):
    _fields_ = [('message', c.c_char * 512)]


Invoke = c.CFUNCTYPE(c.c_int32, State, c.POINTER(Value), U32,
                     c.POINTER(Value), U32, c.POINTER(Error))
Initialize = c.CFUNCTYPE(c.c_int32, c.POINTER(State), c.POINTER(Error))
Cleanup = c.CFUNCTYPE(None, State)
Release = c.CFUNCTYPE(c.c_int32, State, c.c_uint64, c.POINTER(Error))


class Function(c.Structure):
    _fields_ = [('size', U32), ('name', c.c_char_p), ('signature', c.c_char_p),
                ('arguments', U32), ('results', U32), ('invoke', Invoke), ('description', c.c_char_p)]


class Field(c.Structure):
    _fields_ = [('size', U32), ('name', c.c_char_p), ('signature', c.c_char_p), ('flags', U32),
                ('offset', c.c_uint64), ('byte_size', c.c_uint64), ('alignment', c.c_uint64)]


class Method(c.Structure):
    _fields_ = [('size', U32), ('name', c.c_char_p), ('signature', c.c_char_p)]


class Type(c.Structure):
    _fields_ = [('size', U32), ('kind', U32), ('flags', U32), ('name', c.c_char_p),
                ('signature', c.c_char_p), ('fields', c.POINTER(Field)), ('field_count', U32),
                ('methods', c.POINTER(Method)), ('method_count', U32),
                ('byte_size', c.c_uint64), ('alignment', c.c_uint64)]


class Module(c.Structure):
    _fields_ = [('size', U32), ('name', c.c_char_p), ('functions', c.POINTER(Function)),
                ('count', U32), ('initialize', Initialize), ('cleanup', Cleanup),
                ('description', c.c_char_p), ('types', c.POINTER(Type)), ('type_count', U32),
                ('release', Release)]


class Descriptor(c.Structure):
    _fields_ = [('version', U32), ('size', U32), ('modules', c.POINTER(Module)), ('count', U32)]


def read_module(path):
    library = c.CDLL(str(path.resolve()))
    query = library.y1_plugin_query
    query.argtypes = [U32]
    query.restype = c.POINTER(Descriptor)
    assert not query(2)
    descriptor = query(1).contents
    assert (descriptor.version, descriptor.size, descriptor.count) == (1, c.sizeof(Descriptor), 1)
    module = descriptor.modules[0]
    assert module.size == c.sizeof(Module) and module.name == b'ext/sample'
    return library, module


def check(path):
    library, module = read_module(path)
    types = {entry.name: entry for entry in module.types[:module.type_count]}
    assert set(types) == {b'Point', b'Counter', b'Counter.Nested'}
    assert all(entry.size == c.sizeof(Type) for entry in types.values())
    point, counter, nested = (types[name] for name in (b'Point', b'Counter', b'Counter.Nested'))
    assert (point.kind, point.flags, point.method_count, point.byte_size, point.alignment) == (1, 2, 0, 24, 8)
    assert all(field.size == c.sizeof(Field) for field in point.fields[:point.field_count])
    assert [(field.name, field.signature, field.flags, field.offset, field.byte_size, field.alignment)
            for field in point.fields[:point.field_count]] == [
                (b'x', b'i32', 0, 0, 4, 4), (None, None, 4, 8, 8, 8), (b'y', b'i32', 3, 16, 4, 4)]
    assert (counter.kind, counter.flags, counter.field_count) == (2, 1, 2)
    assert not counter.byte_size and not counter.alignment
    assert counter.fields[1].signature == nested.signature
    assert (nested.kind, nested.field_count, nested.method_count) == (1, 1, 0)
    assert nested.signature.endswith(b':Counter.Nested)')
    assert [(method.name, method.signature, method.size)
            for method in counter.methods[:counter.method_count]] == [
                (b'read', b'fn()->(i32;)', c.sizeof(Method)),
                (b'read', b'fn(i32;)->(i32;)', c.sizeof(Method))]

    functions = {(fn.name, fn.signature): fn for fn in module.functions[:module.count]}
    assert len(functions) == 11 and all(fn.size == c.sizeof(Function) for fn in functions.values())
    add32 = functions[b'add', b'fn(i32;)->(i32;)'].invoke
    add64 = functions[b'add', b'fn(i64;)->(i64;)'].invoke
    fill = functions[b'fill', b'fn(const array(f64,-1);array(f64,-1);)->()'].invoke
    fail = functions[b'fail', b'fn()->()'].invoke

    error = Error()
    first, other = State(), State()
    assert module.initialize(c.byref(first), c.byref(error)) == 0, error.message
    try:
        assert module.initialize(c.byref(other), c.byref(error)) == 0, error.message
        result = Value()
        for invoke, state, kind, expected in [(add32, first, 5, 12), (add32, first, 5, 14),
                                               (add32, other, 5, 12), (add64, first, 6, 102)]:
            value = Value(kind, Payload(integer=2))
            assert invoke(state, c.byref(value), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
            assert (result.kind, result.payload.integer) == (kind, expected)
        dimensions = (c.c_uint64 * 1)(2)
        source = (c.c_double * 2)(3.5, -2)
        destination = (c.c_double * 2)()
        args = (Value * 2)(
            Value(13, Payload(array=Array(c.addressof(source), dimensions, 1, 12, 0))),
            Value(13, Payload(array=Array(c.addressof(destination), dimensions, 1, 12, 0))),
        )
        assert fill(first, args, 2, None, 0, c.byref(error)) == 1
        args[1].payload.array.flags = 1
        assert fill(first, args, 2, None, 0, c.byref(error)) == 0, error.message
        assert list(destination) == [7, -4]

        invoke = {name: fn.invoke for (name, _), fn in functions.items() if name != b'add'}
        assert point.signature == b'struct(ext/sample:Point)'
        assert invoke[b'point'](first, c.byref(Value(5, Payload(integer=3))), 1,
                                c.byref(result), 1, c.byref(error)) == 0, error.message
        record = Value(result.kind, Payload(unsigned=result.payload.unsigned))
        assert record.kind == 14 and record.payload.unsigned
        assert invoke[b'sum'](other, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 1
        assert invoke[b'sum'](first, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
        assert result.payload.integer == 45
        assert invoke[b'change'](first, c.byref(record), 1, None, 0, c.byref(error)) == 0, error.message
        assert invoke[b'sum'](first, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
        assert result.payload.integer == 49
        assert module.release(first, record.payload.unsigned, c.byref(error)) == 0, error.message
        assert invoke[b'sum'](first, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 1
        assert invoke[b'makeCounter'](first, None, 0, c.byref(record), 1, c.byref(error)) == 0, error.message
        for _ in range(150):
            assert add32(first, c.byref(Value(5)), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
        assert invoke[b'readCounter'](first, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
        assert result.payload.integer == 3
        assert invoke[b'locateNil'](first, None, 0, c.byref(record), 1, c.byref(error)) == 0, error.message
        assert (record.kind, record.payload.unsigned) == (14, 0)
        assert invoke[b'isNil'](first, c.byref(record), 1, c.byref(result), 1, c.byref(error)) == 0, error.message
        assert (result.kind, result.payload.unsigned) == (1, 1)
        assert fail(first, None, 0, None, 0, c.byref(error)) == 2
        assert b'plugin error' in error.message
    finally:
        module.cleanup(first)
        if other:
            module.cleanup(other)


if __name__ == '__main__':
    check(Path(sys.argv[1]))
