"""Adds GnuTLS from Termux, with which Wine opens secure connections. The packaged Wine looks for it but does not bring it.

It goes to build/added, which added.py packs into the app.
Run: python -I engine/secure.py       (wine.py calls it)
"""
import pathlib, sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import video, wine

WORK = HERE / "build/secure"
PACKAGES = [line.split() + [wine.MAIN] for line in """
pool/main/libg/libgnutls/libgnutls_3.8.14_aarch64.deb bbbf782408c4e006fab1267e75ad1f1380ecffba1075c830362566b2a6dd77f5
pool/main/libg/libgmp/libgmp_6.3.0-2_aarch64.deb 5a3c1325638946ca212ddcb89bffb2c4459b4c90757d6e69f820e176534037fa
pool/main/libn/libnettle/libnettle_4.0+really3.10.2_aarch64.deb f2d2a84083e66beab642e88496eb16976ccdb12d1278466e687f01431db8a5fb
pool/main/libi/libidn2/libidn2_2.3.8-1_aarch64.deb a450a1ba25759ebf78738484a3efee316c51a1fe7bafb0b01a68e2c058a91020
pool/main/libt/libtasn1/libtasn1_4.21.0_aarch64.deb 1d02de3a7e5ef4ff7d893597091176b8ddf135f1ddfacff951f76c18711a7342
pool/main/libu/libunistring/libunistring_1.5_aarch64.deb 8853ca1421d6472046a0683d53084b26db1caa50a3aa2bf6422a1276c7dba69b
pool/main/libi/libiconv/libiconv_1.19.1_aarch64.deb a1c6323eff4f660e16ae6f5832356444b3269c19a4f61146355a49e7c4be5ed1
""".split("\n") if line]
# The packaged Wine has these already.
PRESENT = {*video.SYSTEM, "libz.so.1", "libzstd.so.1", "libandroid-support.so"}
# For keys on smart cards, which games do not have.
CARDS = "libp11-kit.so"
UNUSED = "libnocard.so"
# Gives each thread its own copy of a variable. The compiler calls this, and the package expects it from elsewhere.
PER_THREAD = """
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
struct variable { size_t size, align; void *key; const void *start; };
void *__emutls_get_address(struct variable *v) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    /* The key is stored plus one, because no key yet is null. */
    size_t key = (size_t)__atomic_load_n(&v->key, __ATOMIC_ACQUIRE);
    if (!key) {
        pthread_mutex_lock(&lock);
        if (!(key = (size_t)v->key)) {
            pthread_key_t made;
            if (pthread_key_create(&made, free)) abort();
            __atomic_store_n(&v->key, (void *)(key = (size_t)(unsigned)made + 1), __ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&lock);
    }
    void *copy = pthread_getspecific((pthread_key_t)(key - 1));
    if (!copy) {
        if (posix_memalign(&copy, v->align < sizeof(void *) ? sizeof(void *) : v->align, v->size)) abort();
        if (v->start) memcpy(copy, v->start, v->size);
        else memset(copy, 0, v->size);
        pthread_setspecific((pthread_key_t)(key - 1), copy);
    }
    return copy;
}
"""


def main():
    found = {}
    for package in PACKAGES:
        for tar, m in wine.members(wine.fetch(package)):
            name = m.name.rpartition("/")[2]
            if m.isfile() and m.name.startswith(wine.USR + "lib/") and ".so" in name:
                found[name] = tar.extractfile(m).read()
            elif m.issym() and m.name.startswith(wine.USR + "lib/") and ".so" in name:
                found[name] = m.linkname
    folder = video.ADDED / "lib"
    folder.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(parents=True, exist_ok=True)
    todo, done = ["libgnutls.so"], set()
    while todo:
        name = todo.pop()
        if name in done or name in PRESENT or name == CARDS:
            continue
        done.add(name)
        data = found[name]
        while isinstance(data, str):
            data = found[data]
        file = WORK / name
        file.write_bytes(data)
        needed = [line.split("[")[1].rstrip("]") for line in video.run(video.tool("llvm-readelf"), "-d", file).splitlines() if "(NEEDED)" in line]
        todo += needed
        file.write_bytes(video.trim(data, set(needed) - {CARDS}, UNUSED) if CARDS in needed else data.replace(wine.OLD_LIBRARIES, wine.LIBRARIES))
        video.run(video.tool("llvm-strip"), "--strip-debug", file, "-o", folder / name)
        print(f"{(folder / name).stat().st_size >> 10:7} KB {name}")
    cards = sorted(f for f in video.functions(WORK / "libgnutls.so", "--undefined-only") if f.startswith("p11_"))
    (WORK / "none.c").write_text("".join(f"long {name}(void) {{ return 0; }}\n" for name in cards) + PER_THREAD)
    wine.build([WORK / "none.c", "-shared", "-fPIC", f"-Wl,-soname,{UNUSED}"], folder / UNUSED)


if __name__ == "__main__":
    main()
