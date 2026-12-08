# Typed runtime bridge. Target C aggregate ABI is selected by QBE's -t option.
type :y1_string = { l, l }
export data $y1_g1_context = { l 0 }
data $y1_g1_newline = { b 10 }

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

export function $y1_g1_fail(l %message) {
@entry
    %length =l call $strlen(l %message)
    call $y1_g1_write(w 2, l %message, l %length)
    call $y1_g1_write(w 2, l $y1_g1_newline, l 1)
    call $y1_g1_abort()
    hlt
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

# Descriptor: data, capacity, dimension0, dimension1, owner, generation (6 * l).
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
    %result =l call $y1_g1_alloc(l 48)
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
    ret %result
}

export function $y1_g1_array_validate(l %array) {
@entry
    %ownerptr =l add %array, 32
    %owner =l loadl %ownerptr
    %epochptr =l add %array, 40
    %epoch =l loadl %epochptr
    %currentptr =l add %owner, 40
    %current =l loadl %currentptr
    %valid =w ceql %epoch, %current
    jnz %valid, @done, @error
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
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
    ret %copy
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
    %same_r =w ceql %dr, %sr
    %same_c =w ceql %dc, %sc
    %same =w and %same_r, %same_c
    jnz %same, @assign, @resize
@resize
    jnz %mode, @error, @change
@error
    call $y1_g1_fail(l $y1_g1_array_error)
    hlt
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
    %input =l loadl %source
    %elements =l mul %sr, %sc
    %bytes =l mul %elements, %width
    %ignored =l call $memmove(l %data, l %input, l %bytes)
    ret
}

export function l $y1_g1_array_push(l %array, l %width) {
@entry
    call $y1_g1_array_validate(l %array)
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
    jmp @append
@append
    %next =l add %size, 1
    storel %next, %sizeptr
    %data =l loadl %array
    %offset =l mul %size, %width
    %result =l add %data, %offset
    ret %result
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

export function l $y1_g1_process_args() {
@entry
    %descriptor =l alloc8 16
    %ctx =l loadl $y1_g1_context
    %status =w call $y1_process_args(l %ctx, l %descriptor)
    call $y1_g1_check(w %status)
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
