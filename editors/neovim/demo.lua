local config = debug.getinfo(1, "S").source:sub(2)
local root = vim.fs.dirname(vim.fs.dirname(vim.fs.dirname(vim.fn.fnamemodify(config, ":p"))))
local binary = vim.fn.has("win32") == 1 and "y1-lsp.exe" or "y1-lsp"
local executable = vim.fs.joinpath(root, "build", "g0", binary)

vim.filetype.add({ extension = { y0 = "y1", y1 = "y1" } })
vim.diagnostic.config({ virtual_text = true, underline = true })
vim.opt.number = true

vim.api.nvim_create_autocmd("FileType", {
    pattern = "y1",
    callback = function(event)
        if vim.fn.executable(executable) ~= 1 then
            vim.notify("Build y1-lsp with python tools/build.py", vim.log.levels.ERROR)
            return
        end
        vim.lsp.start({
            name = "y1",
            cmd = { executable, "--stdio" },
            root_dir = vim.fs.dirname(vim.api.nvim_buf_get_name(event.buf)),
            capabilities = { general = { positionEncodings = { "utf-16" } } },
        }, { bufnr = event.buf })
    end,
})
