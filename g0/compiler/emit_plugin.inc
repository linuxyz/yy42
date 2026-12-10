/* Produce the public plugin ABI from the entry module's checked Y1 exports. */
static bool plugin_parameter(const YType *type) {
    if (type->kind != Y_ARRAY) return y1_plugin_scalar_kind(type) != 0 || y1_plugin_record_type(type);
    if (!y1_plugin_scalar_kind(type->element)) return false;
    for (size_t i = 0; i < type->rank; ++i)
        if (type->shape[i] == -2) return false; /* Host-owned arrays cannot be resized. */
    return true;
}

typedef struct {
    const char *name;
    YType *type;
    YVec fields, methods;
    size_t size, alignment;
} PluginTypeExport;

static bool plugin_layout(const YType *type, unsigned depth) {
    if (depth == 128) return false;
    if (type->kind == Y_ARRAY)
        return type->shape[0] >= 0 && plugin_layout(type->element, depth + 1);
    if (type->kind == Y_STRUCT) {
        for (size_t i = 0; i < type->fields.size; ++i)
            if (!plugin_layout(((YParam *)type->fields.data[i])->type, depth + 1)) return false;
        return true;
    }
    return type->kind == Y_INT || type->kind == Y_FLOAT || type->kind == Y_BOOL || type->kind == Y_CHAR;
}

static void collect_plugin_type(Graph *, YVec *, YType *);

static void collect_plugin_signature(Graph *g, YVec *types, const YFunction *function) {
    for (size_t i = 0; i < function->params.size; ++i)
        collect_plugin_type(g, types, ((YParam *)function->params.data[i])->type);
    for (size_t i = 0; i < function->results.size; ++i)
        collect_plugin_type(g, types, function->results.data[i]);
}

static void collect_plugin_type(Graph *g, YVec *types, YType *type) {
    if (type->kind == Y_ARRAY) {
        collect_plugin_type(g, types, type->element);
        return;
    }
    if (type->kind == Y_FUNCTION) {
        for (size_t i = 0; i < type->params.size; ++i) collect_plugin_type(g, types, type->params.data[i]);
        for (size_t i = 0; i < type->results.size; ++i) collect_plugin_type(g, types, type->results.data[i]);
        return;
    }
    if (!y1_plugin_record_type(type) || !y_type_exported(type)) return;
    for (size_t i = 0; i < types->size; ++i)
        if (((PluginTypeExport *)types->data[i])->type == type) return;
    PluginTypeExport *entry = y_alloc(g->y, sizeof(*entry));
    entry->name = y_c_record_name(g->y, type);
    entry->type = type;
    y_push(g->y, types, entry);
    if (plugin_layout(type, 0))
        y_layout(g->y, type, &entry->size, &entry->alignment, (YLoc){type->scope->file, 1, 1});
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        bool public = field->name[0] != '_' && y_type_exported(field->type);
        if (public || entry->alignment) y_push(g->y, &entry->fields, field);
        if (public) collect_plugin_type(g, types, field->type);
    }
    for (size_t i = 0; i < type->methods.size; ++i) {
        YFunction *method = type->methods.data[i];
        if (method != type->destructor && y_function_exported(method)) {
            y_push(g->y, &entry->methods, method);
            collect_plugin_signature(g, types, method);
        }
    }
}

static size_t check_plugin_exports(Graph *g, YCModule *module, YVec *types) {
    size_t count = 0;
    for (size_t i = 0; i < module->exports.size; ++i) {
        YCExport *entry = module->exports.data[i];
        if (entry->kind != 0) continue;
        YFunction *function = entry->definition;
        bool supported = !function->external && !function->returns_position;
        for (size_t j = 0; j < function->params.size; ++j)
            supported &= plugin_parameter(((YParam *)function->params.data[j])->type);
        for (size_t j = 0; j < function->results.size; ++j) {
            YType *result = function->results.data[j];
            supported &= y1_plugin_scalar_kind(result) != 0 || y1_plugin_record_type(result);
        }
        if (!supported)
            y_fail(g->y, function->loc, "[E1911] unsupported plugin export: %s %s",
                   entry->name, entry->signature);
        collect_plugin_signature(g, types, function);
        ++count;
    }
    if (!count) y_fail(g->y, (YLoc){module->file, 1, 1}, "[E1911] module has no public functions");
    return count;
}

static void emit_plugin_types(Graph *g, const YVec *types) {
    for (size_t i = 0; i < types->size; ++i) {
        PluginTypeExport *entry = types->data[i];
        if (entry->fields.size) {
            print(g, "static const Y1PluginField plugin_fields_%zu[] = {\n", i);
            size_t offset = 0;
            for (size_t j = 0; j < entry->fields.size; ++j) {
                YParam *field = entry->fields.data[j];
                size_t size = 0, alignment = 0;
                if (entry->alignment) {
                    y_layout(g->y, field->type, &size, &alignment, field->loc);
                    offset += (alignment - offset % alignment) % alignment;
                }
                unsigned flags = (field->readonly ? Y1_PLUGIN_FIELD_READONLY : 0) |
                                 (field->initial ? Y1_PLUGIN_FIELD_HAS_INITIALIZER : 0);
                fputs("    {sizeof(Y1PluginField), ", g->out);
                if (field->name[0] == '_' || !y_type_exported(field->type)) {
                    fputs("NULL, NULL", g->out);
                    flags = Y1_PLUGIN_FIELD_RESERVED;
                } else {
                    text(g, field->name);
                    fputs(", ", g->out); text(g, y_c_type_signature(g->y, g->output, field->type));
                }
                print(g, ", %u, %zu, %zu, %zu},\n", flags, offset, size, alignment);
                offset += size;
            }
            fputs("};\n", g->out);
        }
        if (entry->methods.size) {
            print(g, "static const Y1PluginMethod plugin_methods_%zu[] = {\n", i);
            for (size_t j = 0; j < entry->methods.size; ++j) {
                YFunction *method = entry->methods.data[j];
                fputs("    {sizeof(Y1PluginMethod), ", g->out); text(g, method->name);
                fputs(", ", g->out); text(g, y_c_function_signature(g->y, g->output, method));
                fputs("},\n", g->out);
            }
            fputs("};\n", g->out);
        }
    }
    fputs("static const Y1PluginType plugin_types[] = {\n", g->out);
    for (size_t i = 0; i < types->size; ++i) {
        PluginTypeExport *entry = types->data[i];
        unsigned flags = (entry->type->destructor ? Y1_PLUGIN_TYPE_HAS_DESTRUCTOR : 0) |
                         (entry->alignment ? Y1_PLUGIN_TYPE_HAS_LAYOUT : 0);
        print(g, "    {sizeof(Y1PluginType), %s, %u, ",
              entry->type->kind == Y_CLASS ? "Y1_PLUGIN_CLASS" : "Y1_PLUGIN_STRUCT",
              flags);
        text(g, entry->name);
        fputs(", ", g->out); text(g, y_c_type_signature(g->y, g->output, entry->type));
        if (entry->fields.size) print(g, ", plugin_fields_%zu, %zu", i, entry->fields.size);
        else fputs(", NULL, 0", g->out);
        if (entry->methods.size) print(g, ", plugin_methods_%zu, %zu", i, entry->methods.size);
        else fputs(", NULL, 0", g->out);
        print(g, ", %zu, %zu},\n", entry->size, entry->alignment);
    }
    fputs("};\n", g->out);
}

static void emit_plugin(Graph *g, YCModule *module, size_t function_count, const YVec *types) {
    fputs("static Y1PluginStatus Y1_PLUGIN_CALL plugin_initialize(void **out, Y1PluginError *error) {\n"
          "    if (!out) return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, \"missing state output\");\n"
          "    *out = NULL;\n"
          "    Y1PluginVM *state = calloc(1, sizeof(*state));\n"
          "    if (!state) return y1_plugin_error(error, Y1_PLUGIN_NO_MEMORY, \"out of memory\");\n", g->out);
    print(g, "    state->objects = calloc(%zu, sizeof(*state->objects));\n", g->size);
    fputs("    if (!state->objects) { free(state); return y1_plugin_error(error, Y1_PLUGIN_NO_MEMORY, \"out of memory\"); }\n"
          "    Y *y = &state->vm;\n"
          "    if (setjmp(y->failure)) {\n"
          "        y1_plugin_error(error, Y1_PLUGIN_RUNTIME_ERROR, y->error);\n"
          "        y_destroy(y); free(state->objects); free(state);\n"
          "        return Y1_PLUGIN_RUNTIME_ERROR;\n"
          "    }\n"
          "    y1_program_objects = state->objects;\n"
          "    initialize_program(y);\n"
          "    *out = state;\n"
          "    return y1_plugin_error(error, Y1_PLUGIN_OK, \"\");\n"
          "}\n"
          "static void Y1_PLUGIN_CALL plugin_cleanup(void *opaque) {\n"
          "    Y1PluginVM *state = opaque;\n"
          "    if (!state) return;\n"
          "    Y *y = &state->vm;\n"
          "    y1_program_objects = state->objects;\n"
          "    if (!state->failed && !setjmp(y->failure)) y_collect(y, true);\n"
          "    y_destroy(y); free(state->objects); free(state);\n"
          "}\n", g->out);
    for (size_t i = 0; i < module->exports.size; ++i) {
        YCExport *entry = module->exports.data[i];
        if (entry->kind != 0) continue;
        print(g, "static Y1PluginStatus Y1_PLUGIN_CALL plugin_invoke_%zu(void *opaque, const Y1PluginValue *args,\n"
                 "    uint32_t count, Y1PluginValue *results, uint32_t result_count, Y1PluginError *error) {\n"
                 "    Y1PluginVM *state = opaque;\n"
                 "    if (!state) return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, \"module not initialized\");\n"
                 "    y1_program_objects = state->objects;\n"
                 "    return y1_plugin_invoke_vm(state, o[%zu], args, count, results, result_count, error);\n"
                 "}\n", i, lookup(g, entry->definition));
    }
    fputs("static const Y1PluginFunction plugin_functions[] = {\n", g->out);
    for (size_t i = 0; i < module->exports.size; ++i) {
        YCExport *entry = module->exports.data[i];
        if (entry->kind != 0) continue;
        YFunction *function = entry->definition;
        fputs("    {sizeof(Y1PluginFunction), ", g->out); text(g, entry->name);
        fputs(", ", g->out); text(g, entry->signature);
        print(g, ", %zu, %zu, plugin_invoke_%zu, NULL},\n", function->params.size, function->results.size, i);
    }
    fputs("};\n", g->out);
    if (types->size) emit_plugin_types(g, types);
    fputs("static const Y1PluginModule plugin_module = {sizeof(Y1PluginModule), ", g->out);
    text(g, g->options->plugin_module);
    print(g, ", plugin_functions, %zu,\n    plugin_initialize, plugin_cleanup, NULL, %s, %zu, y1_plugin_release_vm};\n",
          function_count, types->size ? "plugin_types" : "NULL", types->size);
    fputs("static const Y1PluginDescriptor plugin_descriptor = {Y1_PLUGIN_ABI_VERSION,\n"
          "    sizeof(Y1PluginDescriptor), &plugin_module, 1};\n"
          "Y1_PLUGIN_EXPORT const Y1PluginDescriptor *Y1_PLUGIN_CALL y1_plugin_query(uint32_t host_abi_version) {\n"
          "    return host_abi_version == Y1_PLUGIN_ABI_VERSION ? &plugin_descriptor : NULL;\n"
          "}\n", g->out);
}
