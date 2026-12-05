// 拓扑排序（Kahn）：有向无环图。成功时 out 含全部顶点，返回 true。
import sys/io;

fn topological_sort(const i32[][] g, i32[] out) bool {
    while (out.len > 0) {
        out.pop();
    }
    i32 n = g.len;
    i32[] indeg;
    i32 i = 0;
    i32 u = 0;
    i32 v = 0;
    for (; i < n; i = i + 1) {
        indeg.append(0);
    }
    u = 0;
    for (; u < n; u = u + 1) {
        i = 0;
        for (; i < g[u].len; i = i + 1) {
            v = g[u][i];
            indeg[v] = indeg[v] + 1;
        }
    }
    i32[] q;
    i = 0;
    for (; i < n; i = i + 1) {
        if (indeg[i] == 0) {
            q.append(i);
        }
    }
    i32 head = 0;
    while (head < q.len) {
        u = q[head];
        head = head + 1;
        out.append(u);
        i = 0;
        for (; i < g[u].len; i = i + 1) {
            v = g[u][i];
            indeg[v] = indeg[v] - 1;
            if (indeg[v] == 0) {
                q.append(v);
            }
        }
    }
    return out.len == n;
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

// 0 -> 1 -> 3
//  \-> 2 -/
i32[][] g;
i32[] e0 = [1, 2];
i32[] e1 = [3];
i32[] e2 = [3];
i32[] e3;
g.append(e0);
g.append(e1);
g.append(e2);
g.append(e3);

i32[] order;
bool ok = topological_sort(g, order);
io.out(i32(ok));
io.out("\n");
print_arr(order);
