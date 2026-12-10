# Typed runtime bridge. Target C aggregate ABI is selected by QBE's -t option.
type :y1_string = { l, l }
export data $y1_g1_context = { l 0 }
data $y1_g1_newline = { b 10 }
data $y1_g1_empty_string = { l $y1_g1_newline, l 0, l -1, l 0 }

export function $y1_g1_abort() {
@entry
    %ctx =l loadl $y1_g1_context
    call $y1_context_destroy(l %ctx)
    call $exit(w 1)
    hlt
}

export function $y1_g1_check(w %status) {
@entry
    %bad =w cnew %status, 0
    jnz %bad, @failure, @done
@failure
    %descriptor =l alloc8 16
    %size =l add %descriptor, 8
    %ctx =l loadl $y1_g1_context
    %error =l call $y1_error(l %ctx)
    %length =l call $strlen(l %error)
    storel %error, %descriptor
    storel %length, %size
    %ignored =w call $y1_io_err(l %ctx, :y1_string %descriptor)
    storel $y1_g1_newline, %descriptor
    storel 1, %size
    %ignored2 =w call $y1_io_err(l %ctx, :y1_string %descriptor)
    call $y1_g1_abort()
    hlt
@done
    ret
}

export function $y1_g1_write(w %fd, l %bytes, l %length) {
@entry
    %descriptor =l alloc8 16
    %size =l add %descriptor, 8
    storel %bytes, %descriptor
    storel %length, %size
    %ctx =l loadl $y1_g1_context
    %stderr =w ceqw %fd, 2
    jnz %stderr, @error, @output
@error
    %error_status =w call $y1_io_err(l %ctx, :y1_string %descriptor)
    call $y1_g1_check(w %error_status)
    ret
@output
    %output_status =w call $y1_io_out(l %ctx, :y1_string %descriptor)
    call $y1_g1_check(w %output_status)
    ret
}

export function $y1_g1_put(l %descriptor, w %fd) {
@entry
    %data =l loadl %descriptor
    %sizeptr =l add %descriptor, 8
    %size =l loadl %sizeptr
    call $y1_g1_write(w %fd, l %data, l %size)
    ret
}

data $y1_g1_array_error = { b "array bounds, shape, or invalidated view", b 0 }
data $y1_g1_memory_error = { b "allocation failed", b 0 }
data $y1_g1_string_length_error = { b "string exceeds UTF-16 length limit", b 0 }
data $y1_g1_diag_number = { b ":%d" }
data $y1_g1_diag_number_fmt = { l $y1_g1_diag_number, l 3 }
data $y1_g1_diag_error = { b ": error: " }

export function $y1_g1_fail_at(l %file, w %line, w %column, l %message) {
@entry
    %ctx =l loadl $y1_g1_context
    %buffer =l alloc8 16
    call $y1_g1_put(l %file, w 2)
    %line_number =l extsw %line
    %line_status =w call $y1_sprintf_i64(l %ctx, :y1_string $y1_g1_diag_number_fmt, l %line_number, l %buffer)
    call $y1_g1_check(w %line_status)
    call $y1_g1_put(l %buffer, w 2)
    %column_number =l extsw %column
    %column_status =w call $y1_sprintf_i64(l %ctx, :y1_string $y1_g1_diag_number_fmt, l %column_number, l %buffer)
    call $y1_g1_check(w %column_status)
    call $y1_g1_put(l %buffer, w 2)
    call $y1_g1_write(w 2, l $y1_g1_diag_error, l 9)
    call $y1_g1_put(l %message, w 2)
    call $y1_g1_write(w 2, l $y1_g1_newline, l 1)
    call $y1_g1_abort()
    hlt
}

export function $y1_g1_fail(l %message) {
@entry
    %length =l call $strlen(l %message)
    call $y1_g1_write(w 2, l %message, l %length)
    call $y1_g1_write(w 2, l $y1_g1_newline, l 1)
    call $y1_g1_abort()
    hlt
}

# All language strings in the current bridge contain validated UTF-8. Count
# Unicode scalar starts and add one unit for each four-byte sequence.
export function w $y1_g1_string_utf16_length(l %descriptor) {
@entry
    %data =l loadl %descriptor
    %size_ptr =l add %descriptor, 8
    %size =l loadl %size_ptr
    %limit =l add %data, %size
    jmp @scan
@scan
    %at =l phi @entry %data, @count %next
    %units =l phi @entry 0, @count %updated
    %remaining =w cultl %at, %limit
    jnz %remaining, @count, @check
@count
    %byte =w loadub %at
    %prefix =w and %byte, 192
    %scalar =w cnew %prefix, 128
    %pair =w cugew %byte, 240
    %units_w =w add %scalar, %pair
    %increment =l extuw %units_w
    %updated =l add %units, %increment
    %next =l add %at, 1
    jmp @scan
@check
    %fits =w culel %units, 2147483647
    jnz %fits, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_string_length_error)
    hlt
@done
    %length =w copy %units
    ret %length
}

export function l $y1_g1_alloc(l %bytes) {
@entry
    %ctx =l loadl $y1_g1_context
    %result =l call $y1_alloc(l %ctx, l %bytes)
    %valid =w cnel %result, 0
    jnz %valid, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_memory_error)
    hlt
@done
    ret %result
}

export function $y1_g1_free_temporary(l %data) {
@entry
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %data)
    ret
}

# The C ABI reads only the first two words. Negative reference counts are
# reserved for literal descriptors. A borrowed descriptor owns its header only.
export function l $y1_g1_string_new(w %owns_data) {
@entry
    %result =l call $y1_g1_alloc(l 32)
    %owners =l add %result, 16
    storel 1, %owners
    %ownership =l add %result, 24
    storew %owns_data, %ownership
    ret %result
}

export function l $y1_g1_string_wrap(l %source, w %owns_data) {
@entry
    %result =l call $y1_g1_string_new(w %owns_data)
    call $memcpy(l %result, l %source, l 16)
    ret %result
}

export function l $y1_g1_string_adopt(l %source) {
@entry
    %literal =w ceql %source, $y1_g1_empty_string
    jnz %literal, @empty, @adopt
@empty
    ret %source
@adopt
    %result =l call $y1_g1_string_wrap(l %source, w 1)
    call $y1_g1_free_temporary(l %source)
    ret %result
}

export function $y1_g1_string_retain(l %string) {
@entry
    %present =w cnel %string, 0
    jnz %present, @check, @done
@check
    %owners =l add %string, 16
    %count =l loadl %owners
    %dynamic =w csgtl %count, 0
    jnz %dynamic, @retain, @done
@retain
    %next =l add %count, 1
    storel %next, %owners
    jmp @done
@done
    ret
}

export function $y1_g1_string_release(l %string) {
@entry
    %present =w cnel %string, 0
    jnz %present, @check, @done
@check
    %owners =l add %string, 16
    %count =l loadl %owners
    %dynamic =w csgtl %count, 0
    jnz %dynamic, @release, @done
@release
    %next =l sub %count, 1
    storel %next, %owners
    %live =w cnel %next, 0
    jnz %live, @done, @last
@last
    %ownership =l add %string, 24
    %owns_data =w loadw %ownership
    jnz %owns_data, @buffer, @header
@buffer
    %data =l loadl %string
    call $y1_g1_free_temporary(l %data)
    jmp @header
@header
    call $y1_g1_free_temporary(l %string)
    jmp @done
@done
    ret
}

export function l $y1_g1_string_array_new(l %rows, l %columns, l %width) {
@entry
    %result =l call $y1_g1_struct_array_new(l %rows, l %columns, l %width, l $y1_g1_string_cell_retain, l $y1_g1_string_cell_release)
    ret %result
}

function $y1_g1_string_cell_retain(l %slot) {
@entry
    %value =l loadl %slot
    call $y1_g1_string_retain(l %value)
    ret
}

function $y1_g1_string_cell_release(l %slot) {
@entry
    %value =l loadl %slot
    call $y1_g1_string_release(l %value)
    ret
}

# Host glob results hold separate owned buffers and contiguous descriptors.
# Process arguments hold context-owned buffers and individual descriptors.
export function l $y1_g1_string_array_wrap(l %source, w %arguments) {
@entry
    %length_slot =l add %source, 16
    %length =l loadl %length_slot
    %result =l call $y1_g1_string_array_new(l %length, l 1, l 8)
    %input =l loadl %source
    %output =l loadl %result
    %owns_data =w ceqw %arguments, 0
    jmp @test
@test
    %i =l phi @entry 0, @next_item %next
    %more =w cultl %i, %length
    jnz %more, @copy, @finish
@copy
    %offset =l mul %i, 8
    %raw_slot =l add %input, %offset
    %raw =l loadl %raw_slot
    %str =l call $y1_g1_string_wrap(l %raw, w %owns_data)
    %slot =l add %output, %offset
    storel %str, %slot
    jnz %arguments, @free_header, @next_item
@free_header
    call $y1_g1_free_temporary(l %raw)
    jmp @next_item
@next_item
    %next =l add %i, 1
    jmp @test
@finish
    %nonempty =w cnel %length, 0
    %free_headers =w and %nonempty, %owns_data
    jnz %free_headers, @free_batch, @done
@free_batch
    %batch =l loadl %input
    call $y1_g1_free_temporary(l %batch)
    jmp @done
@done
    call $y1_g1_array_retire(l %source)
    ret %result
}

export function $y1_g1_free_string(l %string) {
@entry
    %data =l loadl %string
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %data)
    call $y1_free(l %ctx, l %string)
    ret
}

# Class header: payload, owning-reference count, drop callback, position count.
export function l $y1_g1_object_wrap(l %payload, l %drop) {
@entry
    %object =l call $y1_g1_alloc(l 32)
    storel %payload, %object
    %count =l add %object, 8
    storel 1, %count
    %callback =l add %object, 16
    storel %drop, %callback
    ret %object
}

function $y1_g1_drop_cstr(l %payload) {
@entry
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %payload)
    ret
}

export function l $y1_g1_cstr(l %string) {
@entry
    %source =l loadl %string
    %length_address =l add %string, 8
    %length =l loadl %length_address
    %capacity =l add %length, 1
    %buffer =l call $y1_g1_alloc(l %capacity)
    %ignored =l call $memcpy(l %buffer, l %source, l %length)
    %end =l add %buffer, %length
    storeb 0, %end
    %value =l call $y1_g1_object_wrap(l %buffer, l $y1_g1_drop_cstr)
    ret %value
}

function $y1_g1_close_resource(l %resource) {
@entry
    %closed =l alloc8 8
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_resource_close(l %ctx, l %resource, l %closed)
    call $y1_g1_check(w %status)
    ret
}

export function l $y1_g1_resource_wrap(l %resource) {
@entry
    %present =w cnel %resource, 0
    jnz %present, @wrap, @nil
@wrap
    %object =l call $y1_g1_object_wrap(l %resource, l $y1_g1_close_resource)
    ret %object
@nil
    ret 0
}

export function l $y1_g1_resource_pointer(l %object) {
@entry
    %present =w cnel %object, 0
    jnz %present, @unwrap, @nil
@unwrap
    %resource =l loadl %object
    ret %resource
@nil
    ret 0
}

export function $y1_g1_resource_retain(l %object) {
@entry
    %present =w cnel %object, 0
    jnz %present, @retain, @done
@retain
    %address =l add %object, 8
    %count =l loadl %address
    %next =l add %count, 1
    storel %next, %address
    jmp @done
@done
    ret
}

export function $y1_g1_resource_release(l %object) {
@entry
    %present =w cnel %object, 0
    jnz %present, @release, @done
@release
    %address =l add %object, 8
    %count =l loadl %address
    %next =l sub %count, 1
    storel %next, %address
    %live =w cnel %next, 0
    jnz %live, @done, @close
@close
    %payload =l loadl %object
    storel 0, %object
    %callback =l add %object, 16
    %drop =l loadl %callback
    call %drop(l %payload)
    %position_count_addr =l add %object, 24
    %positions =l loadl %position_count_addr
    %saved =w cnel %positions, 0
    jnz %saved, @done, @free
@free
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %object)
    jmp @done
@done
    ret
}

export function $y1_g1_object_borrow(l %object) {
@entry
    %address =l add %object, 24
    %count =l loadl %address
    %next =l add %count, 1
    storel %next, %address
    ret
}

export function $y1_g1_object_unborrow(l %object) {
@entry
    %address =l add %object, 24
    %count =l loadl %address
    %next =l sub %count, 1
    storel %next, %address
    %payload =l loadl %object
    %active =l or %payload, %next
    %needed =w cnel %active, 0
    jnz %needed, @done, @free
@free
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %object)
    jmp @done
@done
    ret
}

export function l $y1_g1_bytes_to_string(l %array) {
@entry
    %scalar_count =l alloc4 4
    %source =l loadl %array
    %length_addr =l add %array, 16
    %length =l loadl %length_addr
    %capacity =l add %length, 1
    %buffer =l call $y1_g1_alloc(l %capacity)
    %copied =l call $memcpy(l %buffer, l %source, l %length)
    %descriptor =l call $y1_g1_alloc(l 16)
    storel %buffer, %descriptor
    %size_addr =l add %descriptor, 8
    storel %length, %size_addr
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_str_length(l %ctx, :y1_string %descriptor, l %scalar_count)
    call $y1_g1_check(w %status)
    ret %descriptor
}

export function l $y1_g1_string_to_bytes(l %descriptor) {
@entry
    %source =l loadl %descriptor
    %length_addr =l add %descriptor, 8
    %length =l loadl %length_addr
    %array =l call $y1_g1_array_new(l %length, l 1, l 1)
    %data =l loadl %array
    %copied =l call $memcpy(l %data, l %source, l %length)
    ret %array
}

export function l $y1_g1_char_to_string(w %scalar) {
@entry
    %empty =w ceqw %scalar, 1114112
    jnz %empty, @empty, @encode
@empty
    ret $y1_g1_empty_string
@encode
    %cell =l alloc4 4
    storew %scalar, %cell
    %ctx =l loadl $y1_g1_context
    %result =l call $y1_g1_alloc(l 16)
    %status =w call $y1_utf8_encode(l %ctx, l %cell, l 1, l %result)
    call $y1_g1_check(w %status)
    ret %result
}

export function l $y1_g1_string_to_chars(l %descriptor) {
@entry
    %count_slot =l alloc4 4
    %offset =l alloc8 8
    storel 0, %offset
    %ctx =l loadl $y1_g1_context
    %count_status =w call $y1_str_length(l %ctx, :y1_string %descriptor, l %count_slot)
    call $y1_g1_check(w %count_status)
    %count =l loadsw %count_slot
    %array =l call $y1_g1_array_new(l %count, l 1, l 4)
    %data =l loadl %array
    %bytes =l mul %count, 4
    %end =l add %data, %bytes
    jmp @scan
@scan
    %cell =l phi @entry %data, @decode %next
    %more =w cultl %cell, %end
    jnz %more, @decode, @done
@decode
    %decode_status =w call $y1_utf8_decode(l %ctx, :y1_string %descriptor, l %offset, l %cell)
    call $y1_g1_check(w %decode_status)
    %next =l add %cell, 4
    jmp @scan
@done
    ret %array
}

export function l $y1_g1_char_array_new(l %rows, l %columns, l %width) {
@entry
    %array =l call $y1_g1_array_new(l %rows, l %columns, l %width)
    %data =l loadl %array
    %count =l mul %rows, %columns
    %bytes =l mul %width, %count
    %end =l add %data, %bytes
    jmp @scan
@scan
    %cell =l phi @entry %data, @fill %next
    %more =w cultl %cell, %end
    jnz %more, @fill, @done
@fill
    storew 1114112, %cell
    %next =l add %cell, %width
    jmp @scan
@done
    ret %array
}

# Descriptor: data, capacity, two dimensions, owner, generation, active positions,
# reference elements, struct retain, struct drop, struct stride.
export function l $y1_g1_array_new(l %rows, l %columns, l %width) {
@entry
    %a =w csgel %rows, 0
    %b =w csgtl %columns, 0
    %ab =w and %a, %b
    jnz %ab, @limit, @error
@limit
    %maxrows =l div 2147483647, %columns
    %fits =w cslel %rows, %maxrows
    jnz %fits, @create, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@create
    %result =l call $y1_g1_alloc(l 96)
    %count =l mul %rows, %columns
    %bytes =l mul %count, %width
    %allocation =l add %bytes, 1
    %data =l call $y1_g1_alloc(l %allocation)
    %zero =l call $memset(l %data, w 0, l %bytes)
    storel %data, %result
    %capacity =l add %result, 8
    storel %count, %capacity
    %dim0 =l add %result, 16
    storel %rows, %dim0
    %dim1 =l add %result, 24
    storel %columns, %dim1
    %owner =l add %result, 32
    storel %result, %owner
    %epoch =l add %result, 40
    storel 0, %epoch
    %positions =l add %result, 48
    storel 0, %positions
    ret %result
}

export function l $y1_g1_ref_array_new(l %rows, l %columns, l %width) {
@entry
    %result =l call $y1_g1_array_new(l %rows, l %columns, l %width)
    %references =l add %result, 56
    storew 1, %references
    ret %result
}

export function l $y1_g1_struct_array_new(l %rows, l %columns, l %width, l %retain, l %drop) {
@entry
    %result =l call $y1_g1_array_new(l %rows, l %columns, l %width)
    %retain_slot =l add %result, 64
    %drop_slot =l add %result, 72
    %width_slot =l add %result, 80
    storel %retain, %retain_slot
    storel %drop, %drop_slot
    storel %width, %width_slot
    ret %result
}

function $y1_g1_struct_span(l %data, l %count, l %width, l %action) {
@entry
    %bytes =l mul %count, %width
    %end =l add %data, %bytes
    jmp @test
@test
    %item =l phi @entry %data, @advance %next
    %more =w cultl %item, %end
    jnz %more, @advance, @done
@advance
    call %action(l %item)
    %next =l add %item, %width
    jmp @test
@done
    ret
}

function $y1_g1_ref_span(l %data, l %count, l %action) {
@entry
    %bytes =l mul %count, 8
    %end =l add %data, %bytes
    jmp @test
@test
    %cell =l phi @entry %data, @advance %next
    %more =w cultl %cell, %end
    jnz %more, @advance, @done
@advance
    %item =l loadl %cell
    call %action(l %item)
    %next =l add %cell, 8
    jmp @test
@done
    ret
}

export function $y1_g1_array_validate(l %array) {
@entry
    %ownerptr =l add %array, 32
    %owner =l loadl %ownerptr
    %epochptr =l add %array, 40
    %epoch =l loadl %epochptr
    %currentptr =l add %owner, 40
    %current =l loadl %currentptr
    %same =w ceql %epoch, %current
    %active =w csgel %current, 0
    %valid =w and %same, %active
    jnz %valid, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@done
    ret
}

data $y1_g1_traversal_error = { b "structure change during array traversal", b 0 }

export function $y1_g1_array_traverse(l %array, l %adjustment) {
@entry
    %owner_address =l add %array, 32
    %owner =l loadl %owner_address
    %counter =l add %owner, 88
    %active =l loadl %counter
    %next =l add %active, %adjustment
    storel %next, %counter
    ret
}

function $y1_g1_array_edit(l %array) {
@entry
    %counter =l add %array, 88
    %active =l loadl %counter
    jnz %active, @error, @done
@error
    call $y1_g1_fail(l $y1_g1_traversal_error)
    hlt
@done
    ret
}

export function $y1_g1_array_row(l %result, l %array, l %row, l %width) {
@entry
    call $memcpy(l %result, l %array, l 96)
    %column_address =l add %array, 24
    %columns =l loadl %column_address
    %row_width =l mul %columns, %width
    %offset =l mul %row, %row_width
    %start =l loadl %array
    %data =l add %start, %offset
    storel %data, %result
    %capacity =l add %result, 8
    storel %columns, %capacity
    %row_count =l add %result, 16
    storel %columns, %row_count
    %column_count =l add %result, 24
    storel 1, %column_count
    %positions =l add %result, 48
    storel 0, %positions
    %traversals =l add %result, 88
    storel 0, %traversals
    ret
}

# Retired storage stays addressable until its last outstanding position ends.
export function $y1_g1_array_retire(l %array) {
@entry
    %present =w cnel %array, 0
    jnz %present, @check, @done
@check
    %epoch =l add %array, 40
    %active_epoch =l loadl %epoch
    %active =w csgel %active_epoch, 0
    jnz %active, @retire, @done
@retire
    call $y1_g1_array_edit(l %array)
    storel -1, %epoch
    %data =l loadl %array
    storel 0, %array
    %reference_slot =l add %array, 56
    %references =w loadw %reference_slot
    jnz %references, @release, @struct_test
@struct_test
    %drop_ptr =l add %array, 72
    %drop =l loadl %drop_ptr
    %is_struct =w cnel %drop, 0
    jnz %is_struct, @drop_structs, @free
@drop_structs
    %srows_ptr =l add %array, 16
    %scols_ptr =l add %array, 24
    %stride_ptr =l add %array, 80
    %srows =l loadl %srows_ptr
    %scols =l loadl %scols_ptr
    %stride =l loadl %stride_ptr
    %scount =l mul %srows, %scols
    call $y1_g1_struct_span(l %data, l %scount, l %stride, l %drop)
    jmp @free
@release
    %rows_ptr =l add %array, 16
    %cols_ptr =l add %array, 24
    %rows =l loadl %rows_ptr
    %cols =l loadl %cols_ptr
    %count =l mul %rows, %cols
    call $y1_g1_ref_span(l %data, l %count, l $y1_g1_resource_release)
    jmp @free
@free
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %data)
    %positions =l add %array, 48
    %head =l loadl %positions
    jnz %head, @done, @free_descriptor
@free_descriptor
    call $y1_free(l %ctx, l %array)
    jmp @done
@done
    ret
}

export function w $y1_g1_equal_int(l %left, l %right, l %path) {
@entry
    %comparison =w call $y1_qbe_int_compare(l %left, l %right)
    %equal =w ceqw %comparison, 0
    ret %equal
}

export function w $y1_g1_array_equal(l %left, l %right, l %width, w %strings, l %compare_ref, l %path, w %inline) {
@entry
    call $y1_g1_array_validate(l %left)
    call $y1_g1_array_validate(l %right)
    %lrp =l add %left, 16
    %rrp =l add %right, 16
    %lcp =l add %left, 24
    %rcp =l add %right, 24
    %lr =l loadl %lrp
    %rr =l loadl %rrp
    %lc =l loadl %lcp
    %rc =l loadl %rcp
    %same_rows =w ceql %lr, %rr
    %same_cols =w ceql %lc, %rc
    %same_shape =w and %same_rows, %same_cols
    jnz %same_shape, @compare, @different
@compare
    %left_data =l loadl %left
    %right_data =l loadl %right
    %count =l mul %lr, %lc
    %bytes =l mul %count, %width
    %has_callback =w cnel %compare_ref, 0
    %per_item =w or %strings, %has_callback
    jnz %per_item, @scan, @raw
@raw
    %compare_raw =w call $memcmp(l %left_data, l %right_data, l %bytes)
    %equal =w ceqw %compare_raw, 0
    ret %equal
@scan
    %at =l phi @compare 0, @next %later
    %more =w cultl %at, %bytes
    jnz %more, @item, @same
@item
    %lptr =l add %left_data, %at
    %rptr =l add %right_data, %at
    jnz %inline, @records, @indirect
@records
    %equal_record =w call %compare_ref(l %lptr, l %rptr, l %path)
    jnz %equal_record, @next, @different
@indirect
    %ls =l loadl %lptr
    %rs =l loadl %rptr
    jnz %has_callback, @objects, @text
@objects
    %equal_ref =w call %compare_ref(l %ls, l %rs, l %path)
    jnz %equal_ref, @next, @different
@text
    %ltext =l call $y1_g1_string_or_empty(l %ls)
    %rtext =l call $y1_g1_string_or_empty(l %rs)
    %cmp =w call $y1_g1_string_compare(l %ltext, l %rtext)
    %equal_item =w ceqw %cmp, 0
    jnz %equal_item, @next, @different
@next
    %later =l add %at, %width
    jmp @scan
@different
    ret 0
@same
    ret 1
}

export function $y1_g1_array_initialize(l %array, l %width, l %initialize) {
@entry
    %data =l loadl %array
    %rp =l add %array, 16
    %cp =l add %array, 24
    %rows =l loadl %rp
    %columns =l loadl %cp
    %count =l mul %rows, %columns
    %bytes =l mul %count, %width
    jmp @scan
@scan
    %at =l phi @entry 0, @item %later
    %more =w cultl %at, %bytes
    jnz %more, @item, @done
@item
    %address =l add %data, %at
    call %initialize(l %address)
    %later =l add %at, %width
    jmp @scan
@done
    ret
}

export function $y1_g1_array_position(l %array, l %generation) {
@entry
    call $y1_g1_array_validate(l %array)
    %eptr =l add %array, 40
    %epoch =l loadl %eptr
    %valid =w ceql %epoch, %generation
    jnz %valid, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@done
    ret
}

export function $y1_g1_array_require(l %array, l %rows, l %columns) {
@entry
    call $y1_g1_array_validate(l %array)
    %rp =l add %array, 16
    %r =l loadl %rp
    %cp =l add %array, 24
    %c =l loadl %cp
    %same_r =w ceql %r, %rows
    %same_c =w ceql %c, %columns
    %same =w and %same_r, %same_c
    jnz %same, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@done
    ret
}

export function l $y1_g1_array_clone(l %array, l %width) {
@entry
    call $y1_g1_array_validate(l %array)
    %rptr =l add %array, 16
    %rows =l loadl %rptr
    %cptr =l add %array, 24
    %columns =l loadl %cptr
    %copy =l call $y1_g1_array_new(l %rows, l %columns, l %width)
    %source =l loadl %array
    %destination =l loadl %copy
    %count =l mul %rows, %columns
    %bytes =l mul %count, %width
    %ignored =l call $memcpy(l %destination, l %source, l %bytes)
    %kindptr =l add %array, 56
    %kind =w loadw %kindptr
    jnz %kind, @retain, @struct_test
@struct_test
    %retain_ptr =l add %array, 64
    %retain_struct =l loadl %retain_ptr
    %is_struct =w cnel %retain_struct, 0
    jnz %is_struct, @retain_structs, @done
@retain_structs
    %drop_ptr =l add %array, 72
    %drop_struct =l loadl %drop_ptr
    %copy_retain =l add %copy, 64
    %copy_drop =l add %copy, 72
    %copy_stride =l add %copy, 80
    storel %retain_struct, %copy_retain
    storel %drop_struct, %copy_drop
    storel %width, %copy_stride
    call $y1_g1_struct_span(l %destination, l %count, l %width, l %retain_struct)
    jmp @done
@retain
    %copy_kind =l add %copy, 56
    storew 1, %copy_kind
    call $y1_g1_ref_span(l %destination, l %count, l $y1_g1_resource_retain)
    jmp @done
@done
    ret %copy
}

function $y1_g1_retain_pointer_cell(l %cell) {
@entry
    %value =l loadl %cell
    call $y1_g1_resource_retain(l %value)
    ret
}

function $y1_g1_drop_pointer_cell(l %cell) {
@entry
    %value =l loadl %cell
    call $y1_g1_resource_release(l %value)
    ret
}

# Publish the new contents before releasing the old elements. A release can
# drop the object that owns this descriptor and retire the replacement.
function $y1_g1_managed_array_replace(l %destination, l %input, l %rows, l %columns, w %mode, l %width, l %retain, l %drop) {
@entry
    %old =l loadl %destination
    %capacity =l add %destination, 8
    %rowsp =l add %destination, 16
    %columnsp =l add %destination, 24
    %old_rows =l loadl %rowsp
    %old_columns =l loadl %columnsp
    %old_count =l mul %old_rows, %old_columns
    %count =l mul %rows, %columns
    %bytes =l mul %count, %width
    %allocation =l add %bytes, 1
    %replacement =l call $y1_g1_alloc(l %allocation)
    %copied =l call $memcpy(l %replacement, l %input, l %bytes)
    call $y1_g1_struct_span(l %replacement, l %count, l %width, l %retain)
    %view =w ceqw %mode, 2
    jnz %view, @write_view, @replace
@write_view
    call $y1_g1_struct_span(l %old, l %old_count, l %width, l %drop)
    call $memcpy(l %old, l %replacement, l %bytes)
    %view_context =l loadl $y1_g1_context
    call $y1_free(l %view_context, l %replacement)
    ret
@replace
    storel %replacement, %destination
    storel %count, %capacity
    storel %rows, %rowsp
    storel %columns, %columnsp
    %epochp =l add %destination, 40
    %epoch =l loadl %epochp
    %next =l add %epoch, 1
    storel %next, %epochp
    call $y1_g1_struct_span(l %old, l %old_count, l %width, l %drop)
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %old)
    ret
}

export function $y1_g1_array_assign(l %destination, l %source, l %width, w %mode) {
@entry
    call $y1_g1_array_validate(l %destination)
    call $y1_g1_array_validate(l %source)
    %drptr =l add %destination, 16
    %dcptr =l add %destination, 24
    %srptr =l add %source, 16
    %scptr =l add %source, 24
    %dr =l loadl %drptr
    %dc =l loadl %dcptr
    %sr =l loadl %srptr
    %sc =l loadl %scptr
    %input =l loadl %source
    %kindptr =l add %destination, 56
    %kind =w loadw %kindptr
    %same_r =w ceql %dr, %sr
    %same_c =w ceql %dc, %sc
    %same =w and %same_r, %same_c
    %resizable =w ceqw %mode, 0
    %compatible =w or %same, %resizable
    jnz %compatible, @select, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@select
    %in_place =w ceqw %mode, 2
    jnz %in_place, @choose, @guard
@guard
    call $y1_g1_array_edit(l %destination)
    jmp @choose
@choose
    jnz %kind, @reference, @struct_test
@reference
    call $y1_g1_managed_array_replace(l %destination, l %input, l %sr, l %sc, w %mode, l 8, l $y1_g1_retain_pointer_cell, l $y1_g1_drop_pointer_cell)
    ret
@struct_test
    %retain_ptr =l add %destination, 64
    %retain_struct =l loadl %retain_ptr
    %is_struct =w cnel %retain_struct, 0
    jnz %is_struct, @struct_replace, @scalar
@struct_replace
    %drop_ptr =l add %destination, 72
    %drop_struct =l loadl %drop_ptr
    call $y1_g1_managed_array_replace(l %destination, l %input, l %sr, l %sc, w %mode, l %width, l %retain_struct, l %drop_struct)
    ret
@scalar
    %original =l loadl %destination
    jnz %same, @assign, @change
@change
    %count =l mul %sr, %sc
    %capacityptr =l add %destination, 8
    %capacity =l loadl %capacityptr
    %fits =w cslel %count, %capacity
    jnz %fits, @shape, @allocate
@allocate
    %allocation_bytes =l mul %count, %width
    %allocation =l add %allocation_bytes, 1
    %newdata =l call $y1_g1_alloc(l %allocation)
    storel %newdata, %destination
    storel %count, %capacityptr
    jmp @shape
@shape
    storel %sr, %drptr
    storel %sc, %dcptr
    jmp @assign
@assign
    %view =w ceqw %mode, 2
    jnz %view, @copy, @replace
@replace
    %epochptr =l add %destination, 40
    %epoch =l loadl %epochptr
    %next =l add %epoch, 1
    storel %next, %epochptr
    jmp @copy
@copy
    %data =l loadl %destination
    %elements =l mul %sr, %sc
    %bytes =l mul %elements, %width
    %ignored =l call $memmove(l %data, l %input, l %bytes)
    %moved =w cnel %data, %original
    jnz %moved, @release_buffer, @done
@release_buffer
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %original)
    jmp @done
@done
    ret
}

export function l $y1_g1_array_push(l %array, l %width) {
@entry
    call $y1_g1_array_validate(l %array)
    call $y1_g1_array_edit(l %array)
    %ownerptr =l add %array, 32
    %owner =l loadl %ownerptr
    %own =w ceql %owner, %array
    %sizeptr =l add %array, 16
    %size =l loadl %sizeptr
    %room =w csltl %size, 2147483647
    %valid =w and %own, %room
    jnz %valid, @capacity, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@capacity
    %cptr =l add %array, 8
    %cap =l loadl %cptr
    %enough =w csltl %size, %cap
    jnz %enough, @append, @grow
@grow
    %doubled =l mul %cap, 2
    %newcap =l add %doubled, 1
    %allocation =l mul %newcap, %width
    %newdata =l call $y1_g1_alloc(l %allocation)
    %olddata =l loadl %array
    %oldbytes =l mul %size, %width
    %ignored =l call $memcpy(l %newdata, l %olddata, l %oldbytes)
    storel %newdata, %array
    storel %newcap, %cptr
    %kindptr =l add %array, 56
    %kind =w loadw %kindptr
    %struct_ptr =l add %array, 64
    %struct_retain =l loadl %struct_ptr
    %is_struct =w cnel %struct_retain, 0
    %owns_elements =w or %kind, %is_struct
    jnz %owns_elements, @free, @append
@free
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %olddata)
    jmp @append
@append
    %next =l add %size, 1
    storel %next, %sizeptr
    %data =l loadl %array
    %offset =l mul %size, %width
    %result =l add %data, %offset
    ret %result
}

# A live assignment position stores the previous borrow, its byte offset and validity.
export function $y1_g1_array_borrow(l %array, l %offset, l %position) {
@entry
    %list =l add %array, 48
    %previous =l loadl %list
    %offset_slot =l add %position, 8
    %validity =l add %position, 16
    storel %previous, %position
    storel %offset, %offset_slot
    storew 1, %validity
    storel %position, %list
    ret
}

export function $y1_g1_array_unborrow(l %array, l %position) {
@entry
    %list =l add %array, 48
    %previous =l loadl %position
    storel %previous, %list
    jnz %previous, @done, @last
@last
    %epoch_ptr =l add %array, 40
    %epoch =l loadl %epoch_ptr
    %retired =w csltl %epoch, 0
    jnz %retired, @free, @done
@free
    %ctx =l loadl $y1_g1_context
    call $y1_free(l %ctx, l %array)
    jmp @done
@done
    ret
}

export function l $y1_g1_array_pop(l %array, l %width) {
@entry
    call $y1_g1_array_validate(l %array)
    call $y1_g1_array_edit(l %array)
    %owner_slot =l add %array, 32
    %owner =l loadl %owner_slot
    %own =w ceql %owner, %array
    %size_slot =l add %array, 16
    %size =l loadl %size_slot
    %nonempty =w csgtl %size, 0
    %allowed =w and %own, %nonempty
    jnz %allowed, @remove, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@remove
    %last =l sub %size, 1
    storel %last, %size_slot
    %offset =l mul %last, %width
    %list =l add %array, 48
    %head =l loadl %list
    jmp @scan
@scan
    %position =l phi @remove %head, @advance %next
    %present =w cnel %position, 0
    jnz %present, @match, @done
@match
    %position_offset_slot =l add %position, 8
    %position_offset =l loadl %position_offset_slot
    %removed =w ceql %position_offset, %offset
    jnz %removed, @invalidate, @advance
@invalidate
    %validity =l add %position, 16
    storew 0, %validity
    jmp @advance
@advance
    %next =l loadl %position
    jmp @scan
@done
    %data =l loadl %array
    %cell =l add %data, %offset
    ret %cell
}

function l $y1_g1_normalize(w %index, l %length) {
@entry
    %wide =l extsw %index
    %negative =w csltl %wide, 0
    jnz %negative, @adjust, @positive
@adjust
    %shifted =l add %wide, %length
    jmp @check
@positive
    jmp @check
@check
    %value =l phi @adjust %shifted, @positive %wide
    %lower =w csgel %value, 0
    %upper =w csltl %value, %length
    %valid =w and %lower, %upper
    jnz %valid, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
@done
    ret %value
}

export function l $y1_g1_array_index(l %array, w %first, w %second, w %rank, l %width) {
@entry
    call $y1_g1_array_validate(l %array)
    %rows_ptr =l add %array, 16
    %rows =l loadl %rows_ptr
    %columns_ptr =l add %array, 24
    %columns =l loadl %columns_ptr
    %row =l call $y1_g1_normalize(w %first, l %rows)
    %column =l call $y1_g1_normalize(w %second, l %columns)
    %offset =l mul %row, %columns
    %index =l add %offset, %column
    %byteoffset =l mul %index, %width
    %data =l loadl %array
    %result =l add %data, %byteoffset
    ret %result
}

export function l $y1_g1_concat(l %left, l %right) {
@entry
    %lp =l add %left, 8
    %ll =l loadl %lp
    %rp =l add %right, 8
    %rl =l loadl %rp
    %length =l add %ll, %rl
    %storage =l add %length, 1
    %data =l call $y1_g1_alloc(l %storage)
    %ld =l loadl %left
    %rd =l loadl %right
    %one =l call $memcpy(l %data, l %ld, l %ll)
    %tail =l add %data, %ll
    %two =l call $memcpy(l %tail, l %rd, l %rl)
    %result =l call $y1_g1_alloc(l 16)
    storel %data, %result
    %size =l add %result, 8
    storel %length, %size
    ret %result
}

export function w $y1_g1_string_compare(l %left, l %right) {
@entry
    %left_size_addr =l add %left, 8
    %right_size_addr =l add %right, 8
    %left_size =l loadl %left_size_addr
    %right_size =l loadl %right_size_addr
    %shorter =w cultl %left_size, %right_size
    jnz %shorter, @take_left, @take_right
@take_left
    jmp @prefix
@take_right
    jmp @prefix
@prefix
    %count =l phi @take_left %left_size, @take_right %right_size
    %nonempty =w cnel %count, 0
    jnz %nonempty, @compare, @length
@compare
    %left_data =l loadl %left
    %right_data =l loadl %right
    %order =w call $memcmp(l %left_data, l %right_data, l %count)
    jnz %order, @different, @length
@different
    ret %order
@length
    %longer =w cugtl %left_size, %right_size
    %result =w sub %longer, %shorter
    ret %result
}

export function l $y1_g1_string_or_empty(l %value) {
@entry
    %defined =w cnel %value, 0
    jnz %defined, @defined, @empty
@defined
    ret %value
@empty
    ret $y1_g1_empty_string
}

export function $y1_g1_set_args(w %argc, l %argv) {
@entry
    %count0 =w sub %argc, 1
    %count =l extsw %count0
    %bytes =l mul %count, 16
    %storage =l add %bytes, 1
    %data =l call $y1_g1_alloc(l %storage)
    %descriptor =l alloc8 16
    storel %data, %descriptor
    %size =l add %descriptor, 8
    storel %count, %size
    jmp @loop
@loop
    %i =l phi @entry 0, @body %next
    %more =w csltl %i, %count
    jnz %more, @body, @done
@body
    %argument =l add %i, 1
    %offset =l mul %argument, 8
    %address =l add %argv, %offset
    %text =l loadl %address
    %length =l call $strlen(l %text)
    %destination_offset =l mul %i, 16
    %destination =l add %data, %destination_offset
    storel %text, %destination
    %lenptr =l add %destination, 8
    storel %length, %lenptr
    %next =l add %i, 1
    jmp @loop
@done
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_context_set_args(l %ctx, :y1_string %descriptor)
    call $y1_g1_check(w %status)
    ret
}

function $y1_g1_get_args(l %descriptor) {
@entry
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_process_args(l %ctx, l %descriptor)
    call $y1_g1_check(w %status)
    ret
}

export function w $y1_g1_argument_count() {
@entry
    %descriptor =l alloc8 16
    call $y1_g1_get_args(l %descriptor)
    %size_ptr =l add %descriptor, 8
    %size =w loadw %size_ptr
    ret %size
}

export function l $y1_g1_argument_at(w %number) {
@entry
    %descriptor =l alloc8 16
    call $y1_g1_get_args(l %descriptor)
    %index =w sub %number, 1
    %size_ptr =l add %descriptor, 8
    %size =w loadw %size_ptr
    %present =w cultw %index, %size
    jnz %present, @found, @missing
@found
    %data =l loadl %descriptor
    %wide =l extuw %index
    %offset =l mul %wide, 16
    %value =l add %data, %offset
    ret %value
@missing
    ret $y1_g1_empty_string
}

export function l $y1_g1_process_args() {
@entry
    %descriptor =l alloc8 16
    call $y1_g1_get_args(l %descriptor)
    %data =l loadl %descriptor
    %sizeptr =l add %descriptor, 8
    %size =l loadl %sizeptr
    %result =l call $y1_g1_array_new(l %size, l 1, l 8)
    %output =l loadl %result
    jmp @loop
@loop
    %i =l phi @entry 0, @body %next
    %more =w csltl %i, %size
    jnz %more, @body, @done
@body
    %source_offset =l mul %i, 16
    %source =l add %data, %source_offset
    %copy =l call $y1_g1_alloc(l 16)
    %ignored =l call $memcpy(l %copy, l %source, l 16)
    %output_offset =l mul %i, 8
    %destination =l add %output, %output_offset
    storel %copy, %destination
    %next =l add %i, 1
    jmp @loop
@done
    ret %result
}

export function l $y1_g1_process_args_owned() {
@entry
    %legacy =l call $y1_g1_process_args()
    %result =l call $y1_g1_string_array_wrap(l %legacy, w 1)
    ret %result
}

export function l $y1_g1_argument_at_owned(w %number) {
@entry
    %legacy =l call $y1_g1_argument_at(w %number)
    %result =l call $y1_g1_string_wrap(l %legacy, w 0)
    ret %result
}

export function l $y1_g1_concat_owned(l %left, l %right) {
@entry
    %legacy =l call $y1_g1_concat(l %left, l %right)
    %result =l call $y1_g1_string_adopt(l %legacy)
    ret %result
}

export function l $y1_g1_char_to_string_owned(w %scalar) {
@entry
    %legacy =l call $y1_g1_char_to_string(w %scalar)
    %result =l call $y1_g1_string_adopt(l %legacy)
    ret %result
}

export function l $y1_g1_bytes_to_string_owned(l %array) {
@entry
    %legacy =l call $y1_g1_bytes_to_string(l %array)
    %result =l call $y1_g1_string_adopt(l %legacy)
    ret %result
}

export function l $y1_g1_join_owned(l %separator, l %pieces) {
@entry
    %legacy =l call $y1_g1_join(l %separator, l %pieces)
    %result =l call $y1_g1_string_adopt(l %legacy)
    ret %result
}

function l $y1_g1_pack_strings(l %array, l %count) {
@entry
    %source =l loadl %array
    %bytes =l mul %count, 16
    %arguments =l call $y1_g1_alloc(l %bytes)
    jmp @loop
@loop
    %i =l phi @entry 0, @argument %next
    %more =w cultl %i, %count
    jnz %more, @argument, @done
@argument
    %source_offset =l mul %i, 8
    %slot =l add %source, %source_offset
    %value =l loadl %slot
    %string =l call $y1_g1_string_or_empty(l %value)
    %dest_offset =l mul %i, 16
    %dest =l add %arguments, %dest_offset
    %copy_result =l call $memcpy(l %dest, l %string, l 16)
    %next =l add %i, 1
    jmp @loop
@done
    ret %arguments
}

export function l $y1_g1_join(l %separator, l %pieces) {
@entry
    %count_addr =l add %pieces, 16
    %count =l loadl %count_addr
    %packed =l call $y1_g1_pack_strings(l %pieces, l %count)
    %result =l call $y1_g1_alloc(l 16)
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_str_join(l %ctx, :y1_string %separator, l %packed, l %count, l %result)
    call $y1_free(l %ctx, l %packed)
    call $y1_g1_check(w %status)
    ret %result
}

export function $y1_g1_process_run(l %array, l %input, l %directory, l %result) {
@entry
    %count_addr =l add %array, 16
    %count =l loadl %count_addr
    %arguments =l call $y1_g1_pack_strings(l %array, l %count)
    %descriptor =l alloc8 16
    storel %arguments, %descriptor
    %size_addr =l add %descriptor, 8
    storel %count, %size_addr
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_process_run(l %ctx, :y1_string %descriptor, :y1_string %input, :y1_string %directory, l %result)
    call $y1_free(l %ctx, l %arguments)
    call $y1_g1_check(w %status)
    ret
}
