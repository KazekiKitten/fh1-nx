// FH1-nx: MemoriaControl against a model of deko3d 0.5.0's command buffer (dk_cmdbuf.cpp: appendCtrlCmd, clear and the
// destructor, with the chunks that clear forgets).
#include "renderer/fh1_dk_memoria_control.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <set>

using fh1::deko::MemoriaControl;

namespace {

int g_fallos = 0;
void Comprobar(bool bien, const char* que) {
  if (!bien) {
    std::printf("FAIL: %s\n", que);
    ++g_fallos;
  }
}

std::set<void*> g_vivos;  // what the model holds from cbAlloc and has not given to cbFree

void* Alloc(size_t al, size_t n) {
  void* p = MemoriaControl::Pedir(al, n);
  g_vivos.insert(p);
  return p;
}
void Free(void* p) {
  g_vivos.erase(p);
  MemoriaControl::Soltar(p);
}

struct Chunk {
  Chunk* next;
  size_t size;
};

struct CmdBuf {
  Chunk *cur = nullptr, *libre = nullptr;
  char *pos = nullptr, *end = nullptr;

  void Append(size_t n, int valor) {
    if (size_t(end - pos) < n) {
      Chunk* c = libre;
      if (c) {
        libre = c->next;
      } else {
        c = static_cast<Chunk*>(Alloc(16, 1024));
        c->size = 1024 - sizeof(Chunk);
      }
      c->next = cur;
      cur = c;
      pos = reinterpret_cast<char*>(c + 1);
      end = pos + c->size;
    }
    std::memset(pos, valor, n);
    pos += n;
  }
  void Clear() {  // as in 0.5.0: only the newest chunk goes to the free list
    if (cur) {
      cur->next = libre;
      libre = cur;
      cur = nullptr;
    }
    pos = end = nullptr;
  }
};

CmdBuf* Crear() { return new (Alloc(16, sizeof(CmdBuf))) CmdBuf(); }
void Destruir(CmdBuf* c) {
  c->Clear();
  for (Chunk *k = c->libre, *n; k; k = n) {
    n = k->next;
    Free(k);
  }
  Free(c);
}
void Grabar(CmdBuf* c, int despachos) {
  for (int i = 0; i < despachos; ++i) c->Append(140, i);
}

}  // namespace

int main() {
  // The loss itself, so that the model is known to show it: 100 dispatches, dkCmdBufClear every frame.
  {
    CmdBuf* c = Crear();
    for (int f = 0; f < 100; ++f) {
      c->Clear();
      Grabar(c, 100);
    }
    Comprobar(g_vivos.size() > 1000, "the model of deko3d loses chunks without the pool");
    Destruir(c);
    for (void* p : g_vivos) std::free(p);
    g_vivos.clear();
  }

  // With the pool: the same chunks serve every frame, also after a longer frame.
  {
    MemoriaControl pool;
    CmdBuf* c = nullptr;
    std::set<void*> usados;
    size_t tras_primero = 0;
    for (int f = 0; f < 1000; ++f) {
      {
        MemoriaControl::Uso uso(pool);
        if (c) Destruir(c);
        pool.Reiniciar();
        c = Crear();
      }
      void* ajeno = MemoriaControl::Pedir(16, 1024);  // another deko3d object, made between the two parts
      {
        MemoriaControl::Uso uso(pool);
        Grabar(c, f == 500 ? 200 : 100);
        MemoriaControl::Soltar(ajeno);  // not the pool's: really freed
      }
      usados.insert(g_vivos.begin(), g_vivos.end());
      g_vivos.clear();
      if (f == 0) tras_primero = usados.size();
      if (f == 499) Comprobar(usados.size() == tras_primero, "500 equal frames use the first frame's chunks");
    }
    Comprobar(usados.size() < 3 * tras_primero, "a longer frame adds its own chunks once");
    MemoriaControl::Uso uso(pool);
    Destruir(c);
  }

  // A Uso ends with its scope, and one inside another gives the outer back.
  {
    MemoriaControl a, b;
    void* pa;
    {
      MemoriaControl::Uso ua(a);
      pa = MemoriaControl::Pedir(16, 64);
      {
        MemoriaControl::Uso ub(b);
        Comprobar(MemoriaControl::Pedir(16, 64) != pa, "the inner pool is another");
      }
      a.Reiniciar();
      Comprobar(MemoriaControl::Pedir(16, 64) == pa, "the outer pool is back");
      a.Reiniciar();
      void* grande = MemoriaControl::Pedir(64, 4096);  // a bigger block in the place of a smaller one
      Comprobar(grande && !(reinterpret_cast<uintptr_t>(grande) & 63), "bigger and more aligned");
      std::memset(grande, 1, 4096);
    }
    void* fuera = MemoriaControl::Pedir(16, 64);
    MemoriaControl::Soltar(fuera);
  }

  std::puts(g_fallos ? "memoria_control_test: FAILED" : "memoria_control_test: all passed");
  return g_fallos != 0;
}
