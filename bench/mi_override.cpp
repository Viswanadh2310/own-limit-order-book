// Route every allocation through mimalloc, for the benchmark only.
//
// Why operator new rather than linking mimalloc and hoping: on Windows,
// transparently replacing malloc needs mimalloc's redirect DLL. Overriding
// the global operator new/delete is portable, explicit, and sufficient here,
// because everything the book allocates -- std::list nodes, std::map nodes,
// vector buffers, hash table storage -- goes through operator new.
//
// Enabled with -DLOB_MIMALLOC=ON. The engine itself is untouched: this file
// is linked into the benchmark and nothing else.

#include <mimalloc.h>

#include <cstddef>
#include <new>

void* operator new(std::size_t n) {
    void* p = mi_malloc(n);
    if (!p) throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t n) {
    void* p = mi_malloc(n);
    if (!p) throw std::bad_alloc();
    return p;
}

void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return mi_malloc(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return mi_malloc(n); }

void operator delete(void* p) noexcept { mi_free(p); }
void operator delete[](void* p) noexcept { mi_free(p); }
void operator delete(void* p, std::size_t) noexcept { mi_free(p); }
void operator delete[](void* p, std::size_t) noexcept { mi_free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { mi_free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { mi_free(p); }

void* operator new(std::size_t n, std::align_val_t a) {
    void* p = mi_malloc_aligned(n, static_cast<std::size_t>(a));
    if (!p) throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t n, std::align_val_t a) {
    void* p = mi_malloc_aligned(n, static_cast<std::size_t>(a));
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p, std::align_val_t a) noexcept {
    mi_free_aligned(p, static_cast<std::size_t>(a));
}

void operator delete[](void* p, std::align_val_t a) noexcept {
    mi_free_aligned(p, static_cast<std::size_t>(a));
}

void operator delete(void* p, std::size_t, std::align_val_t a) noexcept {
    mi_free_aligned(p, static_cast<std::size_t>(a));
}

void operator delete[](void* p, std::size_t, std::align_val_t a) noexcept {
    mi_free_aligned(p, static_cast<std::size_t>(a));
}
