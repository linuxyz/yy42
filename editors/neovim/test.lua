local function test()
    local app = vim.fn.bufnr(vim.fn.fnamemodify("editors/lsp-demo/app.y1", ":p"))
    local dependency = vim.fn.bufnr(vim.fn.fnamemodify("editors/lsp-demo/data.y1", ":p"))
    assert(app > 0 and dependency > 0, "Open both demonstration files")
    assert(vim.wait(15000, function()
        return vim.iter(vim.diagnostic.get(app)):any(function(item)
            return item.code == "E0122" and item.lnum == 7
        end)
    end, 25), "E0122 did not arrive")

    vim.api.nvim_buf_set_text(dependency, 0, 0, 0, 6, { "" })
    assert(vim.wait(15000, function()
        return #vim.diagnostic.get(app) == 0
    end, 25), "Diagnostic did not clear after editing without saving")
    assert(vim.fn.readfile(vim.api.nvim_buf_get_name(dependency))[1]:match("^const "),
        "The demonstration dependency must remain unchanged on disk")
end

local ok, message = pcall(test)
if not ok then
    io.stderr:write(tostring(message) .. "\n")
    vim.cmd("cquit")
else
    print("Neovim displays E0122 and clears it after an unsaved dependency edit.")
    vim.cmd("qa!")
end
