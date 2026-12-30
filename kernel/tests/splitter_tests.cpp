// What CellSplitter makes of a cell: a kind (D, V, B, S or E, in Chunk::Kind's order) and the names of each chunk.
#include "cell_splitter.h"
#include <cstdio>
int fails=0;
void t(const char* src, const char* want, std::set<std::string> vars={"a","b","x","p"}){
  std::string got; const char* k[]={"D","V","B","S","E"};
  for(auto&c:neptune::CellSplitter::split(src,vars)){ if(!got.empty())got+=" "; got+=k[c.kind]; for(auto&n:c.names)got+=":"+n; }
  if(got!=want){ fails++; printf("FAIL %s\n  want %s\n  got  %s\n",src,want,got.c_str()); }
}
int main(){
  t("matrix a = matrix::of<float>({1,2}); a * b; a & b","V:a S E"); t("matrix c = a*b;","V:c"); t("T * q;","V:q"); t("a.print();","S");
  t("matrix m(3, 4);","V:m"); t("matrix m(x);","V:m"); t("matrix f(matrix);","D:f"); t("matrix f(matrix w, float lr = 0.1) { return w; }","D:f");
  t("auto f = [&](int i){ return i; };","V:f"); t("auto [g, s, h] = r.subplots<A, B>(1, 3);","V:np_unpacked_g_s_h D:g D:s D:h"); t("matrix& r = a;","B:r"); t("float v[3] = {1,2,3};","B:v");
  t("int i = 1, *j = nullptr, k(3);","V:i V:j V:k"); t("std::map<int, std::vector<int>> m;","V:m"); t("std::vector v{1,2};","B:v"); t("auto t = std::pair<int, foo>(1, 2);","V:t");
  t("for (int i = 0; i < 3; i++) { a = a + 1; } a","S E"); t("if (x) { } else { } b","S E"); t("if (x) f(); else g(); b","S E"); t("do { x++; } while (x < 3); b","S E"); t("try { f(); } catch (...) { } b","S E");
  t("struct P { int x; }; P q{1};","D:P V:q"); t("enum class E : int { A, B };","D:E"); t("struct P q = {1};","V:q"); t("template <class T> T sq(T v) { return v * v; } sq(3)","D:sq E");
  t("template <> struct H<int> { };","D"); t("namespace n { int f(); }","D:n"); t("using V = std::vector<int>;","D:V"); t("using namespace std;","D"); t("constexpr int N = 4;","D:N"); t("static int c = 0;","V:c");
  t("#include <vector>\n#define N 3\nint z = N;","D D:N V:z"); t("#if 1\nint q;\n#endif\nx","D E"); t("f(*p);","S"); t("void (*fp)(int) = g;","B:fp"); t("P::P(int x) : v(x) {}","D:P::P"); t("void P::go() const { }","D:P::go");
  t("matrix operator+(P l, P r) { return l; }","D:operator+(P l, P r)"); t("std::cout << x << \"a;b{\" << '}';","S"); t("x = 3; x += 2; x++","S S E"); t("[&]{ x = 1; }();","S"); t("std::thread([]{ f(); }).join();","S"); t("return;","S");
  t("const float lr = 0.1f;","V:lr"); t("const auto& q = a;","B:q"); t("unsigned long long n = 5;","V:n"); t("a[0, R()] = b;","S"); t("matrix::sin(x)","E"); t("if (a < b && x > 3) x = 1;","S"); t("a < b","E"); t("auto s = R\"(a;\"{)\"; x","V:s E");
  t("auto [g, s, h] = r.subplots<A, B, C>(1, 3);","V:np_unpacked_g_s_h D:g D:s D:h"); t("auto t = std::tuple<int, A, B, C<int, A, B>>(), u = 3;","V:t V:u"); t("bool c = a < b, d = x > 3;","V:c V:d"); t("bool c = a < b, d(x > 3), e;","V:c V:d V:e");
  t("// only a comment",""); t("@interface A : NSObject\n- (void)f;\n@end\nx","D E"); t("std::function<float(float)> g = f;","V:g"); t("Foo y","V:y"); t("while (r.is_open()) r.poll();","S"); t("int n = a < b ? 1 : 2, m = 3;","V:n V:m"); t("delete p;","S"); t("auto w = f(x);","V:w"); t("matrix y = x[R(), 3], z = y;","V:y V:z"); t("inline float g(float v) { return v; }","D:g"); t("extern \"C\" int puts2(const char*);","D");
  printf("%d failures\n",fails);
  return fails != 0;
}
