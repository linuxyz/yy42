// Dijkstra：非负权图，O(V^2) 抽最小。边用 struct Edge。
import sys/io;

struct Edge {
    i32 to;
    i32 w;
};

fn dijkstra(const Edge[][] g, i32 src, i32[] dist) {
    i32 n = g.len;
    while (dist.len > 0) {
        dist.pop();
    }
    bool[] used;
    i32 i = 0;
    for (; i < n; i = i + 1) {
        dist.append(2147483647);
        used.append(false);
    }
    dist[src] = 0;
    for (i32 iter = 0; iter < n; iter = iter + 1) {
        i32 u = -1;
        i = 0;
        for (; i < n; i = i + 1) {
            if (!used[i]) {
                if (u < 0 || dist[i] < dist[u]) {
                    u = i;
                }
            }
        }
        if (u < 0 || dist[u] == 2147483647) {
            return;
        }
        used[u] = true;
        i = 0;
        for (; i < g[u].len; i = i + 1) {
            Edge e = g[u][i];
            if (dist[u] <= 2147483647 - e.w) {
                i32 nd = dist[u] + e.w;
                if (nd < dist[e.to]) {
                    dist[e.to] = nd;
                }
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

Edge[][] g;
Edge[] e0;
e0.append(Edge{to: 1, w: 1});
e0.append(Edge{to: 2, w: 4});
Edge[] e1;
e1.append(Edge{to: 2, w: 2});
e1.append(Edge{to: 3, w: 5});
Edge[] e2;
e2.append(Edge{to: 3, w: 1});
Edge[] e3;
g.append(e0);
g.append(e1);
g.append(e2);
g.append(e3);

i32[] dist;
dijkstra(g, 0, dist);
print_arr(dist);
