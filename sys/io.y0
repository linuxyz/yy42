// 系统模块 sys/io。
// 这里的 extern 由解释器实现，不按 C ABI 链接。
// 签名可以用 y0 类型。普通 C 库的 extern 规则不变。
// in() 从标准输入读一行，不含换行符。读到文件结束（EOF）时返回什么，尚未规定。
// out 写到标准输出，err 写到标准错误，都不自动换行。

extern {
    fn in() str;
    fn out(str s);
    fn out(i32 n);
    fn err(str s);
    fn err(i32 n);
};
