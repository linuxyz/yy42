#include "yy42.h"
#include <string.h>

/* Homogeneous arrays own typed bytes. Locations are created only when an
   operation needs a stable assignable position; they never own element values. */
size_t y_storage_size(YType *t) {
    switch (t->kind) {
    case Y_BOOL: return 1;
    case Y_CHAR: return 4;
    case Y_INT: case Y_FLOAT: return (size_t)t->bits / 8;
    case Y_STR: return sizeof(YText);
    case Y_FUNCTION: return sizeof(void *) * 2;
    default: return sizeof(void *);
    }
}

bool y_storage_alive(YAggregate *a) {
    return a && !a->storage_dead && (!a->borrow_source || y_storage_alive(a->borrow_source));
}
static unsigned char *cell_data(YCell *c) {
    return c->storage ? y_array_data(c->storage) + c->index * c->storage->element_size : c->data;
}
static uint64_t generation(YAggregate *a, size_t i) {
    while(a->borrow_source){i+=a->offset;a=a->borrow_source;}
    return a->generations?a->generations[i]:0;
}
bool y_same_receiver_position(YCell *left, YCell *right) {
    while (left->alias) left = left->alias;
    while (right->alias) right = right->alias;
    if (left == right) return true;
    if (!left->storage || !right->storage || left->generation != right->generation) return false;
    size_t left_index = left->index, right_index = right->index;
    YAggregate *a = left->storage, *b = right->storage;
    while (a->borrow_source) { left_index += a->offset; a = a->borrow_source; }
    while (b->borrow_source) { right_index += b->offset; b = b->borrow_source; }
    return a == b && left_index == right_index;
}
bool y_cell_alive(YCell *c) {
    return c && c->alive && (!c->storage || (y_storage_alive(c->storage) &&
        c->index<c->storage->size && c->generation==generation(c->storage,c->index)));
}
static void position(YCell *c, YAggregate *a, size_t i) {
    *c=(YCell){0};c->alive=true;c->type=a->element;c->storage=a;c->index=i;c->generation=generation(a,i);
    if(a->element->kind==Y_BOOL || (a->element->kind==Y_INT && a->element->bits<=32))c->scalar=y_item_integer(a,i);
}
YCell *y_array_borrow(YAggregate *a, size_t i, YCell *slot) {
    if (!a->element) return a->items[i];
    *slot = (YCell){0};
    position(slot, a, i);
    return slot;
}
YCell *y_position(Y *y, YNode *n, YAggregate *a, size_t i) {
    if(a->element && y->saved_location_node==n && y->saved_location_depth==(size_t)y->depth) {
        position(y->saved_location_cell,a,i);return y->saved_location_cell;
    }
    return y_item(y,a,i);
}
YCell *y_saved_location(Y *y, YNode *n, YCell *slot) {
    YNode *previous=y->saved_location_node;YCell *cell=y->saved_location_cell;size_t depth=y->saved_location_depth;
    y->saved_location_node=n;y->saved_location_cell=slot;y->saved_location_depth=y->depth;
    YCell *out=y_locate(y,n);
    y->saved_location_node=previous;y->saved_location_cell=cell;y->saved_location_depth=depth;
    return out;
}
static YValue load(YType *t, const unsigned char *p) {
    YValue v = {0}; v.type = t;
    switch (t->kind) {
    case Y_INT: {
        size_t n = y_storage_size(t); bool negative = t->sign && (p[n-1] & 128);
        unsigned carry = negative;
        for (size_t i=0;i<n;++i) {
            unsigned byte = negative ? (unsigned)(p[i] ^ 255) + carry : p[i];
            carry = byte >> 8;
            v.integer.words[i/4] |= (uint32_t)(byte & 255) << ((i%4)*8);
        }
        v.integer.negative = negative; break;
    }
    case Y_FLOAT:
        if (t->bits == 32) { float f; memcpy(&f,p,4); v.real=f; }
        else memcpy(&v.real,p,8);
        break;
    case Y_BOOL: v.boolean = *p != 0; break;
    case Y_CHAR: memcpy(&v.character,p,4); break;
    case Y_STR: memcpy(&v.text,p,sizeof(v.text)); break;
    case Y_FUNCTION:
        memcpy(&v.function,p,sizeof(v.function));
        memcpy(&v.receiver,p+sizeof(v.function),sizeof(v.receiver)); break;
    case Y_MODULE: memcpy(&v.module,p,sizeof(v.module)); break;
    default: memcpy(&v.aggregate,p,sizeof(v.aggregate)); break;
    }
    return v;
}
static void store(unsigned char *p, YValue v) {
    switch (v.type->kind) {
    case Y_INT: {
        unsigned carry = v.integer.negative;
        for (size_t i=0;i<y_storage_size(v.type);++i) {
            unsigned byte = (v.integer.words[i/4] >> ((i%4)*8)) & 255;
            if (v.integer.negative) { byte = (byte ^ 255) + carry; carry=byte >> 8; }
            p[i]=(unsigned char)byte;
        }
        break;
    }
    case Y_FLOAT:
        if (v.type->bits==32) { float f=(float)v.real; memcpy(p,&f,4); }
        else memcpy(p,&v.real,8);
        break;
    case Y_BOOL: *p=v.boolean; break;
    case Y_CHAR: memcpy(p,&v.character,4); break;
    case Y_STR: memcpy(p,&v.text,sizeof(v.text)); break;
    case Y_FUNCTION:
        memcpy(p,&v.function,sizeof(v.function));
        memcpy(p+sizeof(v.function),&v.receiver,sizeof(v.receiver)); break;
    case Y_MODULE: memcpy(p,&v.module,sizeof(v.module)); break;
    default: memcpy(p,&v.aggregate,sizeof(v.aggregate)); break;
    }
}
YValue y_cell_value(YCell *c) { return load(c->type,cell_data(c)); }

void y_cell_set(Y *y, YCell *c, YValue v) {
    if (!c->storage && (!c->data || c->type != v.type)) {
        size_t size=y_storage_size(v.type);
        c->data=size<=sizeof(c->local)?c->local:y_alloc(y,size);
    }
    c->type=v.type; store(cell_data(c),v); c->scalar=0;
    if(v.type->kind==Y_BOOL)c->scalar=v.boolean;
    else if(v.type->kind==Y_INT && v.type->bits<=32) {
        int64_t magnitude=v.integer.words[0];c->scalar=v.integer.negative?-magnitude:magnitude;
    }
}







YValue y_item_value(YAggregate *a, size_t i) {
    return a->element ? load(a->element,y_array_data(a)+i*a->element_size) : y_cell_value(a->items[i]);
}
YCell *y_item(Y *y, YAggregate *a, size_t i) {
    if(!a->element)return a->items[i];
    if(!a->items)a->items=y_alloc(y,a->capacity*sizeof(*a->items));
    if(!a->items[i]) {
        YCell *c=y_alloc(y,sizeof(*c));position(c,a,i);
        a->items[i]=c;
    }
    return a->items[i];
}
void y_item_set(Y *y, YAggregate *a, size_t i, YValue v) {
    if(!a->element){y_cell_set(y,a->items[i],v);return;}
    if(a->items && a->items[i])y_cell_set(y,a->items[i],v);
    else store(y_array_data(a)+i*a->element_size,v);
}
void y_array_layout(Y *y, YAggregate *a) {
    /* Only the first dimension can change length. Its stride depends solely
       on the trailing dimensions, including when the array is empty. */
    if(a->rank<2)return;
    a->strides=y_alloc(y,a->rank*sizeof(*a->strides));
    size_t stride=1;
    for(size_t i=a->rank;i--;) {
        a->strides[i]=stride;
        if(a->shape[i]<0 || (a->shape[i] && stride>SIZE_MAX/(size_t)a->shape[i]))
            y_fail(y,(YLoc){0},"array layout overflow");
        stride*=(size_t)a->shape[i];
    }
}
void y_array_init(Y *y, YAggregate *a, YType *element, size_t size) {
    a->element=element; a->element_size=y_storage_size(element);a->size=a->capacity=size;
    if(size>SIZE_MAX/a->element_size)y_fail(y,(YLoc){0},"array allocation overflow");
    a->data=y_alloc(y,size*a->element_size);
    y_array_layout(y,a);
}
YAggregate *y_array_view(Y *y, YAggregate *a, size_t offset, size_t size) {
    YAggregate *v=y_alloc(y,sizeof(*v));v->borrow_source=a;v->offset=offset;
    v->element=a->element;v->element_size=a->element_size;v->size=v->capacity=size;
    if(!a->element){v->items=y_alloc(y,size*sizeof(*v->items));memcpy(v->items,a->items+offset,size*sizeof(*v->items));}
    y_push(y,&a->views,v);return v;
}
YValue y_array_pop(Y *y, YAggregate *a, YLoc loc) {
    y_check_traversal_edit(y, a, loc);
    if(!a->size)y_fail(y,loc,"pop from empty array");
    size_t i=a->size-1;YValue out=y_copy(y,y_item_value(a,i));
    if(!a->generations)a->generations=y_alloc(y,a->capacity*sizeof(*a->generations));
    if(a->generations[i]==UINT64_MAX)y_fail(y,loc,"array position generation exhausted");
    ++a->generations[i];
    if(a->items && a->items[i]){a->items[i]->alive=false;a->items[i]=NULL;}
    for(size_t j=0;j<a->views.size;++j){YAggregate *v=a->views.data[j];if(v->offset+v->size>i)y_end_storage(y,v);}
    y_invalidate(y,y_item_value(a,i));--a->size;a->shape[0]=(int64_t)a->size;return out;
}
