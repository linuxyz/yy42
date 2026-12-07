#include "builtins/registry.hpp"
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <cwctype>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace y1 {
struct FileHandle {
    FILE *file = nullptr;
    bool closed = false;
    ~FileHandle() {
        if (file && !closed)
            std::fclose(file);
    }
};
struct DirHandle {
    std::vector<std::string> names;
    size_t position = 0;
    bool closed = false;
};
static bool glob_match(const std::string &p, const std::string &s) {
    size_t i = 0, j = 0, star = std::string::npos, mark = 0;
    while (j < s.size()) {
        if (i < p.size() && (p[i] == '?' || p[i] == s[j])) {
            ++i;
            ++j;
        } else if (i < p.size() && p[i] == '*') {
            star = i++;
            mark = j;
        } else if (star != std::string::npos) {
            i = star + 1;
            j = ++mark;
        } else
            return false;
    }
    while (i < p.size() && p[i] == '*')
        ++i;
    return i == p.size();
}

static std::shared_ptr<FileHandle> require_file(BuiltinContext &ctx, size_t i) {
    auto h = ctx.handle<FileHandle>(ctx.args().at(i), "file");
    if (h->closed)
        fail(ctx.location(), "file is closed");
    return h;
}
static std::shared_ptr<DirHandle> require_dir(BuiltinContext &ctx) {
    auto h = ctx.handle<DirHandle>(ctx.args().at(0), "directory");
    if (h->closed)
        fail(ctx.location(), "directory is closed");
    return h;
}
static BuiltinResults impl_open(BuiltinContext &ctx) {
    auto filename = ctx.path(0);
    std::string mode = ctx.text(1);
    if (mode != "r" && mode != "w" && mode != "a" && mode != "r+" && mode != "w+" && mode != "a+" &&
        mode != "rb" && mode != "wb" && mode != "ab" && mode != "r+b" && mode != "w+b" &&
        mode != "a+b")
        fail(ctx.location(), "unsupported file mode");
    if (mode.find('b') == std::string::npos)
        mode += 'b';
    FILE *fp = nullptr;
#ifdef _WIN32
    auto wm = utf16(decode_utf8(mode));
    fp = _wfopen(filename.c_str(), reinterpret_cast<const wchar_t *>(wm.c_str()));
#else
    fp = std::fopen(filename.c_str(), mode.c_str());
#endif
    if (!fp)
        return {ctx.defaults(ctx.type("class"))};
    auto h = std::make_shared<FileHandle>();
    h->file = fp;
    return {ctx.manage("file", h, fp, [h]() {
        if (!h->closed) {
            h->closed = true;
            std::fclose(h->file);
        }
    })};
}

static BuiltinResults impl_close(BuiltinContext &ctx) {
    if (!ctx.args()[0].object)
        return {ctx.boolean(false)};
    auto h = ctx.handle<FileHandle>(ctx.args()[0], "file");
    if (h->closed)
        return {ctx.boolean(false)};
    h->closed = true;
    return {ctx.boolean(std::fclose(h->file) == 0)};
}

static BuiltinResults impl_read(BuiltinContext &ctx) {
    auto h = require_file(ctx, 0);
    int64_t count = ctx.integer_arg(1);
    if (count < 0 || count > 64 * 1024 * 1024)
        fail(ctx.location(), "invalid read size");
    std::string s(size_t(count), '\0');
    s.resize(std::fread(s.data(), 1, size_t(count), h->file));
    if (std::ferror(h->file))
        fail(ctx.location(), "file read failed");
    return {ctx.bytes(s)};
}

enum class Operation_fs_readline { readline, getc };
template <Operation_fs_readline operation>
static BuiltinResults impl_readline(BuiltinContext &ctx) {
    auto h = require_file(ctx, 0);
    std::string s;
    int c = 0;
    while ((c = std::fgetc(h->file)) != EOF) {
        s += char(c);
        if (operation == Operation_fs_readline::getc) {
            unsigned char lead = static_cast<unsigned char>(c);
            int extra = lead < 0x80                    ? 0
                        : lead >= 0xc2 && lead <= 0xdf ? 1
                        : lead >= 0xe0 && lead <= 0xef ? 2
                        : lead >= 0xf0 && lead <= 0xf4 ? 3
                                                       : -1;
            if (extra < 0)
                fail(ctx.location(), "invalid UTF-8 input");
            while (extra--) {
                int part = std::fgetc(h->file);
                if (part == EOF)
                    fail(ctx.location(), "incomplete UTF-8 input");
                s += char(part);
            }
            break;
        }
        if (c == '\n')
            break;
    }
    if (std::ferror(h->file))
        fail(ctx.location(), "file read failed");
    bool available = !s.empty();
    if (operation == Operation_fs_readline::readline && !s.empty() && s.back() == '\n') {
        s.pop_back();
        if (!s.empty() && s.back() == '\r')
            s.pop_back();
    }
    return {ctx.utf8_string(s), ctx.boolean(available)};
}

static BuiltinResults impl_write(BuiltinContext &ctx) {
    auto h = require_file(ctx, 0);
    std::string s;
    if (ctx.args()[1].type->kind == Kind::Str)
        s = ctx.text(1);
    else
        for (auto &c : ctx.args()[1].aggregate->items)
            s += char(c->value.integer.low());
    size_t count = std::fwrite(s.data(), 1, s.size(), h->file);
    if (count != s.size())
        fail(ctx.location(), "file write failed");
    return (ctx.result_count() == 0) ? std::vector<Value>{}
                                     : std::vector<Value>{ctx.integer(int64_t(count))};
}

static BuiltinResults impl_flush(BuiltinContext &ctx) {
    return {ctx.boolean(std::fflush(require_file(ctx, 0)->file) == 0)};
}

static BuiltinResults impl_eof(BuiltinContext &ctx) {
    auto h = require_file(ctx, 0);
    int c = std::fgetc(h->file);
    if (c == EOF) {
        if (std::ferror(h->file))
            fail(ctx.location(), "file read failed");
        return {ctx.boolean(true)};
    }
    std::ungetc(c, h->file);
    return {ctx.boolean(false)};
}

static BuiltinResults impl_seek(BuiltinContext &ctx) {
    int origin = int(ctx.integer_arg(2));
    if (origin < 0 || origin > 2)
        fail(ctx.location(), "invalid seek origin");
    auto h = require_file(ctx, 0);
#ifdef _WIN32
    int rc = _fseeki64(h->file, ctx.integer_arg(1), origin);
#else
    int rc = fseeko(h->file, ctx.integer_arg(1), origin);
#endif
    return {ctx.boolean(rc == 0)};
}

static BuiltinResults impl_tell(BuiltinContext &ctx) {

#ifdef _WIN32
    auto pos = _ftelli64(require_file(ctx, 0)->file);
#else
    auto pos = ftello(require_file(ctx, 0)->file);
#endif
    if (pos < 0)
        fail(ctx.location(), "tell failed");
    return {ctx.integer(pos, ctx.type("i64"))};
}

static BuiltinResults impl_fileno(BuiltinContext &ctx) {

#ifdef _WIN32
    return {ctx.integer(_fileno(require_file(ctx, 0)->file))};
#else
    return {ctx.integer(fileno(require_file(ctx, 0)->file))};
#endif
}

static BuiltinResults impl_binmode(BuiltinContext &ctx) {
    require_file(ctx, 0);
    return {ctx.boolean(true)};
}

static BuiltinResults impl_opendir(BuiltinContext &ctx) {
    std::error_code ec;
    std::vector<std::string> names;
    for (fs::directory_iterator it(ctx.path(0), ec), end; !ec && it != end; it.increment(ec))
        names.push_back(it->path().filename().u8string());
    if (ec)
        return {ctx.defaults(ctx.type("class"))};
    std::sort(names.begin(), names.end());
    auto h = std::make_shared<DirHandle>();
    h->names = std::move(names);
    return {ctx.manage("directory", h, h.get(), [h]() { h->closed = true; })};
}

static BuiltinResults impl_readdir(BuiltinContext &ctx) {
    auto h = require_dir(ctx);
    if (h->position == h->names.size())
        return {ctx.utf8_string(""), ctx.boolean(false)};
    return {ctx.utf8_string(h->names[h->position++]), ctx.boolean(true)};
}

static BuiltinResults impl_rewinddir(BuiltinContext &ctx) {
    require_dir(ctx)->position = 0;
    return {};
}

static BuiltinResults impl_telldir(BuiltinContext &ctx) {
    return {ctx.integer(int64_t(require_dir(ctx)->position))};
}

static BuiltinResults impl_seekdir(BuiltinContext &ctx) {
    auto h = require_dir(ctx);
    if (ctx.integer_arg(1) < 0 || uint64_t(ctx.integer_arg(1)) > h->names.size())
        fail(ctx.location(), "directory position invalid");
    h->position = size_t(ctx.integer_arg(1));
    return {};
}

static BuiltinResults impl_closedir(BuiltinContext &ctx) {
    auto h = require_dir(ctx);
    h->closed = true;
    return {ctx.boolean(true)};
}

enum class Operation_fs_stat { stat, lstat };
template <Operation_fs_stat operation> static BuiltinResults impl_stat(BuiltinContext &ctx) {
    std::error_code ec;
    auto target = ctx.path(0);
    auto status = operation == Operation_fs_stat::stat ? fs::status(target, ec)
                                                       : fs::symlink_status(target, ec);
    bool exists = !ec && fs::exists(status);
    int64_t size = exists && fs::is_regular_file(status) ? int64_t(fs::file_size(target, ec)) : 0;
    return {ctx.boolean(exists), ctx.integer(size, ctx.type("i64")),
            ctx.boolean(exists && fs::is_regular_file(status)),
            ctx.boolean(exists && fs::is_directory(status))};
}

static BuiltinResults impl_exists(BuiltinContext &ctx) {
    std::error_code ec;
    return {ctx.boolean(fs::exists(ctx.path(0), ec) && !ec)};
}

static BuiltinResults impl_isfile(BuiltinContext &ctx) {
    std::error_code ec;
    return {ctx.boolean(fs::is_regular_file(ctx.path(0), ec) && !ec)};
}

static BuiltinResults impl_isdir(BuiltinContext &ctx) {
    std::error_code ec;
    return {ctx.boolean(fs::is_directory(ctx.path(0), ec) && !ec)};
}

static BuiltinResults impl_mkdir(BuiltinContext &ctx) {
    std::error_code ec;
    return {ctx.boolean(fs::create_directory(ctx.path(0), ec) && !ec)};
}

static BuiltinResults impl_rmdir(BuiltinContext &ctx) {
    std::error_code ec;
    return {ctx.boolean(fs::remove(ctx.path(0), ec) && !ec)};
}

static BuiltinResults impl_rename(BuiltinContext &ctx) {
    std::error_code ec;
    fs::rename(ctx.path(0), ctx.path(1), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_chdir(BuiltinContext &ctx) {
    std::error_code ec;
    fs::current_path(ctx.path(0), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_cwd(BuiltinContext &ctx) {
    return {ctx.utf8_string(fs::current_path().u8string())};
}

static BuiltinResults impl_chmod(BuiltinContext &ctx) {
    std::error_code ec;
    fs::permissions(ctx.path(0), fs::perms(ctx.integer_arg(1)), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_truncate(BuiltinContext &ctx) {
    std::error_code ec;
    if (ctx.integer_arg(1) < 0)
        fail(ctx.location(), "negative file length");
    fs::resize_file(ctx.path(0), uint64_t(ctx.integer_arg(1)), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_link(BuiltinContext &ctx) {
    std::error_code ec;
    fs::create_hard_link(ctx.path(0), ctx.path(1), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_symlink(BuiltinContext &ctx) {
    std::error_code ec;
    fs::create_symlink(ctx.path(0), ctx.path(1), ec);
    return {ctx.boolean(!ec)};
}

static BuiltinResults impl_readlink(BuiltinContext &ctx) {
    std::error_code ec;
    auto target = fs::read_symlink(ctx.path(0), ec);
    if (ec)
        fail(ctx.location(), "readlink failed");
    return {ctx.utf8_string(target.u8string())};
}

static BuiltinResults impl_glob(BuiltinContext &ctx) {
    std::error_code ec;
    auto pattern = ctx.path(0);
    auto parent = pattern.parent_path();
    if (parent.empty())
        parent = ".";
    Value result = ctx.defaults(ctx.array(ctx.type("str"), {-2}));
    std::vector<std::string> names;
    for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec))
        if (glob_match(pattern.filename().u8string(), it->path().filename().u8string()))
            names.push_back(pattern.has_parent_path() ? it->path().u8string()
                                                      : it->path().filename().u8string());
    if (ec)
        fail(ctx.location(), "glob directory failed");
    std::sort(names.begin(), names.end());
    for (auto &s : names)
        result.aggregate->items.push_back(std::make_shared<Slot>(Slot{ctx.utf8_string(s)}));
    result.aggregate->shape = {int64_t(names.size())};
    return {result};
}

static std::string path_absolute(BuiltinContext &ctx, std::string) {
    return fs::absolute(ctx.path(0)).lexically_normal().u8string();
}
static std::string path_canonical(BuiltinContext &ctx, std::string) {
    return fs::canonical(ctx.path(0)).u8string();
}
static std::string path_join(BuiltinContext &ctx, std::string, std::string) {
    return (ctx.path(0) / ctx.path(1)).lexically_normal().u8string();
}
static std::string path_parent(BuiltinContext &ctx, std::string) {
    return ctx.path(0).parent_path().u8string();
}
static std::string path_filename(BuiltinContext &ctx, std::string) {
    return ctx.path(0).filename().u8string();
}
static std::string path_extension(BuiltinContext &ctx, std::string) {
    return ctx.path(0).extension().u8string();
}
static bool path_is_absolute(BuiltinContext &ctx, std::string) {
    return ctx.path(0).is_absolute();
}
void register_filesystem(BuiltinRegistry &registry) {
    registry.scalar("sys/fs", "absolute", &path_absolute,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "canonical", &path_canonical,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "join", &path_join,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "parent", &path_parent,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "filename", &path_filename,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "extension", &path_extension,
                    Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.scalar("sys/fs", "is_absolute", &path_is_absolute,
                    Effects::MayFail | Effects::FileSystem);

    registry.add("sys/fs", "fn open(const str path, const str mode) class;", &impl_open,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate |
                     Effects::MutateArgument);
    registry.add("sys/fs", "fn close(class handle) bool;", &impl_close,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn read(class handle, i32 count) u8[*];", &impl_read,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.add("sys/fs", "fn sysread(class handle, i32 count) u8[*];", &impl_read,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.add("sys/fs", "fn write(class handle, const u8[] bytes) i32;", &impl_write,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn syswrite(class handle, const u8[] bytes) i32;", &impl_write,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn print(class handle, const str text);", &impl_write,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn readline(class handle) (str, bool);",
                 &impl_readline<Operation_fs_readline::readline>,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.add("sys/fs", "fn getc(class handle) (str, bool);",
                 &impl_readline<Operation_fs_readline::getc>,
                 Effects::MayFail | Effects::Allocate | Effects::FileSystem);
    registry.add("sys/fs", "fn seek(class handle, i64 offset, i32 origin) bool;", &impl_seek,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn sysseek(class handle, i64 offset, i32 origin) bool;", &impl_seek,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn tell(class handle) i64;", &impl_tell,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn eof(class handle) bool;", &impl_eof,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn flush(class handle) bool;", &impl_flush,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn fileno(class handle) i32;", &impl_fileno,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn binmode(class handle) bool;", &impl_binmode,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn opendir(const str path) class;", &impl_opendir,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate |
                     Effects::MutateArgument);
    registry.add("sys/fs", "fn closedir(class handle) bool;", &impl_closedir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn readdir(class handle) (str, bool);", &impl_readdir,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.add("sys/fs", "fn rewinddir(class handle);", &impl_rewinddir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn seekdir(class handle, i32 position);", &impl_seekdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn telldir(class handle) i32;", &impl_telldir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn stat(const str path) (bool, i64, bool, bool);",
                 &impl_stat<Operation_fs_stat::stat>, Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn lstat(const str path) (bool, i64, bool, bool);",
                 &impl_stat<Operation_fs_stat::lstat>, Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn exists(const str path) bool;", &impl_exists,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn isfile(const str path) bool;", &impl_isfile,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn isdir(const str path) bool;", &impl_isdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn mkdir(const str path) bool;", &impl_mkdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn rmdir(const str path) bool;", &impl_rmdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn unlink(const str path) bool;", &impl_rmdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn rename(const str source, const str target) bool;", &impl_rename,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn chdir(const str path) bool;", &impl_chdir,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn cwd() str;", &impl_cwd,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate);
    registry.add("sys/fs", "fn chmod(const str path, i32 mode) bool;", &impl_chmod,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn truncate(const str path, i64 size) bool;", &impl_truncate,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn link(const str source, const str target) bool;", &impl_link,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn symlink(const str source, const str target) bool;", &impl_symlink,
                 Effects::MayFail | Effects::FileSystem);
    registry.add("sys/fs", "fn readlink(const str path) str;", &impl_readlink,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate |
                     Effects::MutateArgument);
    registry.add("sys/fs", "fn glob(const str pattern) str[*];", &impl_glob,
                 Effects::MayFail | Effects::FileSystem | Effects::Allocate |
                     Effects::MutateArgument);
}
} // namespace y1
