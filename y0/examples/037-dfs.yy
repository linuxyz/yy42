// DFS：递归遍历邻接表，记录发现顺序。
import sys/io;

fn dfs_visit(const i32[][] g, bool[] seen, i32[] order, i32 u) {
    seen[u] = true;
    order.append(u);
    for (i32 i = 0; i < g[u].len; i = i + 1) {
        i32 v = g[u][i];
        if (!seen[v]) {
            dfs_visit(g, seen, order, v);
        }
    }
}

fn dfs(const i32[][] g, i32 src, i32[] order) {
    while (order.len > 0) {
        order.pop();
    }
    i32 n = g.len;
    bool[] seen;
    for (i32 i = 0; i < n; i = i + 1) {
        seen.append(false);
    }
    dfs_visit(g, seen, order, src);
}

fn print_arr(const i32[] a) {
    io.out("[");
    for (i32 i = 0; i < a.len; i = i + 1) {
        if (i != 0) {
            io.out(" ");
        }
        io.out(a[i]);
    }
    io.out("]\n");
}

i32[][] g;
i32[] e0 = [1, 2];
i32[] e1 = [0, 3];
i32[] e2 = [0];
i32[] e3 = [1];
g.append(e0);
g.append(e1);
g.append(e2);
g.append(e3);

i32[] order;
dfs(g, 0, order);
print_arr(order);
