// BFS：无权图邻接表，顶点为 i32。打印从源点出发的访问顺序。
import sys/io;

fn bfs(const i32[][] g, i32 src, i32[] order) {
    while (order.len > 0) {
        order.pop();
    }
    i32 n = g.len;
    bool[] seen;
    i32 i = 0;
    for (; i < n; i = i + 1) {
        seen.append(false);
    }
    i32[] q;
    q.append(src);
    seen[src] = true;
    i32 head = 0;
    while (head < q.len) {
        i32 u = q[head];
        head = head + 1;
        order.append(u);
        i = 0;
        for (; i < g[u].len; i = i + 1) {
            i32 v = g[u][i];
            if (!seen[v]) {
                seen[v] = true;
                q.append(v);
            }
        }
    }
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

// 0-1-2
//  \|/
//   3
i32[][] g;
i32[] e0 = [1, 3];
i32[] e1 = [0, 2];
i32[] e2 = [1, 3];
i32[] e3 = [0, 2];
g.append(e0);
g.append(e1);
g.append(e2);
g.append(e3);

i32[] order;
bfs(g, 0, order);
print_arr(order);
