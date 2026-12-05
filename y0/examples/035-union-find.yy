// 并查集：路径压缩 + 按秩合并。
import sys/io;

fn uf_init(i32[] parent, i32[] rank, i32 n) {
    while (parent.len > 0) {
        parent.pop();
    }
    while (rank.len > 0) {
        rank.pop();
    }
    for (i32 i = 0; i < n; i = i + 1) {
        parent.append(i);
        rank.append(0);
    }
}

fn uf_find(i32[] parent, i32 x) i32 {
    if (parent[x] != x) {
        parent[x] = uf_find(parent, parent[x]);
    }
    return parent[x];
}

fn uf_union(i32[] parent, i32[] rank, i32 a, i32 b) bool {
    i32 ra = uf_find(parent, a);
    i32 rb = uf_find(parent, b);
    if (ra == rb) {
        return false;
    }
    if (rank[ra] < rank[rb]) {
        parent[ra] = rb;
    } else if (rank[rb] < rank[ra]) {
        parent[rb] = ra;
    } else {
        parent[rb] = ra;
        rank[ra] = rank[ra] + 1;
    }
    return true;
}

i32[] parent;
i32[] rank;
uf_init(parent, rank, 5);
uf_union(parent, rank, 0, 1);
uf_union(parent, rank, 1, 2);
uf_union(parent, rank, 3, 4);
io.out(i32(uf_find(parent, 0) == uf_find(parent, 2)));
io.out("\n");
io.out(i32(uf_find(parent, 0) == uf_find(parent, 4)));
io.out("\n");
