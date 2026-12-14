"""Link only the English G2P and number verbalization parts of Mecari.
Requires Emscripten, CMake, curl, and a host C++ compiler.
"""

import os
import shlex
import subprocess as sp
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import manifest
import upstream

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent / "build" / "mecari"
DEST = HERE.parent / "src/hanezu_tts/mecari_data"
ROOT.mkdir(parents=True, exist_ok=True)
os.chdir(ROOT)
# Do not embed the developer's checkout path in reader.wasm diagnostics.
flags = shlex.split(os.environ.get("EMCC_CFLAGS", ""))
flags.append(f"-ffile-prefix-map={HERE.parent}=/source/hanezu-tts")
os.environ["EMCC_CFLAGS"] = shlex.join(flags)
upstream.fetch()
OUT = Path("wasm")
GEN = OUT / "generated"
JOBS = int(os.getenv("JOBS", "8"))


def run(*args):
    sp.run(args, check=True)


def write(path, s):
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text() != s:
        path.write_text(s)


if not Path("build-flat/flatc").exists():
    run(
        "cmake",
        "-S",
        "flatbuffers",
        "-B",
        "build-flat",
        "-DFLATBUFFERS_BUILD_TESTS=OFF",
        "-DFLATBUFFERS_BUILD_FLATLIB=OFF",
        "-DCMAKE_BUILD_TYPE=Release",
    )
    run("cmake", "--build", "build-flat", "--target", "flatc", "-j", str(JOBS))
if not (OUT / "absl/absl/status/libabsl_status_builder.a").exists():
    run(
        "emcmake",
        "cmake",
        "-S",
        "abseil-cpp",
        "-B",
        OUT / "absl",
        "-DABSL_BUILD_TESTING=OFF",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_CXX_STANDARD=20",
        "-DCMAKE_CXX_FLAGS=-funsigned-char -fsized-deallocation -fno-exceptions",
    )
    run("cmake", "--build", OUT / "absl", "-j", str(JOBS))

f = "mecari/foreign_script/foreign_to_kana"
write(
    GEN / "tcmalloc/malloc_extension.h",
    "#ifndef NDEBUG\n#error This build only supports NDEBUG\n#endif\n",
)
for header in ["ret_check", "status_builder", "status_macros"]:
    write(GEN / ("gloop/util/status/" + header + ".h"), '#include "compat.h"\n')
for name in [
    f + "/short_string_prefix_map",
    f + "/vocabulary/g2p_vocabulary",
    "subako_nlp/structured_perceptron/feature_indexer",
    f + "/foreign_to_kana_model_data",
]:
    out = GEN / Path(name).parent
    if (GEN / (name + ".lite.fbs.h")).exists():
        continue
    src = "mecari/" if name.startswith("mecari") else "subako-nlp/"
    run(
        "build-flat/flatc",
        "--cpp",
        "--cpp-std",
        "c++17",
        "--scoped-enums",
        "--keep-prefix",
        "--filename-suffix",
        ".lite.fbs",
        "-I",
        "mecari",
        "-I",
        "subako-nlp",
        "-o",
        out,
        src + name + ".fbs",
    )


# Romaji constraints are populated from the external table at initialization.
write(GEN / f / "invalid_romaji_bigrams.h", "#pragma once\ninline bool kInvalidBigrams[26][26];\n")

# No Japanese sentence model or output-annotation FlatBuffer is linked.
write(
    OUT / "gloop/enforce_gloop_support.h",
    "#pragma once\nstatic_assert(sizeof(void*)==4 && (char)-1>0);\n#define GLOOP_OPENSOURCE 1\n",
)
write(
    OUT / "mecari/pron_type.h",
    "#pragma once\nnamespace mecari { enum class PronType {kProns,kReadings,kTenji}; }\n",
)
# The hosts normalize Unicode. Only lowercased ASCII words reach the lattice.
write(
    OUT / "subako_nlp/unicode/utf8_normalize.h",
    """#pragma once
#include "absl/status/status.h"
namespace subako_nlp {
inline absl::Status Utf8NormalizeToNFC(std::string*) { return absl::OkStatus(); }
}""",
)
write(
    OUT / "subako_nlp/unicode/utf8_fold_case.h",
    """#pragma once
#include "absl/status/status.h"
#include "absl/strings/ascii.h"
namespace subako_nlp {
inline absl::Status Utf8FoldCase(absl::string_view s, std::string& out) {
  out=absl::AsciiStrToLower(s); return absl::OkStatus();
}
}""",
)
inc = [
    OUT,
    GEN,
    HERE,
    "mecari",
    "subako-nlp",
    "gloop",
    "abseil-cpp",
    "marisa/include",
    "marisa/lib",
    "xxHash",
    "flatbuffers/include",
]


def sources(prefix, stem):
    return [Path(prefix) / (s + ".cc") for s in stem.split()]


src = sources(
    "mecari/mecari/foreign_script/foreign_to_kana",
    """foreign_to_kana g2p_lattice g2p_feature_extractor
    vocabulary/g2p_vocabulary short_string_prefix_map romaji_to_kana""",
)
src += sources(
    "mecari/mecari/semiotic", "japanese_number_factorization japanese_number_verbalization"
)
src += sources(
    "subako-nlp/subako_nlp",
    """structured_perceptron/feature structured_perceptron/feature_indexer
    hamlex/list_offsets int_encoding/int_decode unicode/unicode_string unicode/utf8_decode
    unicode/utf8_encode unicode/utf8_code_point_iterator""",
)
src += sources(
    "gloop/gloop/util",
    "coding/elias_fano/nthbit coding/elias_fano/options coding/varint gtl/unique_array",
)
# Port the two Linux-specific allocation helpers without editing upstream.
for name in ("elias_fano/coding.cc", "coder.cc"):
    path = Path("gloop/gloop/util/coding") / name
    text = (
        path.read_text()
        .replace("auto res = __size_returning_new(size);", "")
        .replace(
            "static_cast<unsigned char*>(res.p), res.n",
            "static_cast<unsigned char*>(::operator new(size)), size",
        )
    )
    text = text.replace(
        "absl::strings_internal::STLStringResizeUninitialized(\n      &encoded, ", "encoded.resize("
    )
    write(OUT / path.name, text)
    src.append(OUT / path.name)
src.append(Path("xxHash/xxhash.c"))
src += sorted(Path("marisa/lib").rglob("*.cc"))
src += sorted(HERE.glob("*.cc"))


def compile_one(f):
    target = OUT / (str(f.relative_to(HERE) if f.is_absolute() else f).replace("/", "_") + ".o")
    if not target.exists() or target.stat().st_mtime < max(
        f.stat().st_mtime,
        Path(__file__).stat().st_mtime,
        *(p.stat().st_mtime for p in HERE.glob("*.h") if f.is_absolute()),
    ):
        cmd = ["emcc"] if f.suffix == ".c" else ["em++", "-std=c++20", "-fsized-deallocation"]
        if f.suffix == ".cc" and "marisa" not in str(f):
            cmd.append("-fno-exceptions")
        run(
            *cmd,
            "-O3",
            "-DNDEBUG",
            "-funsigned-char",
            "-Wno-deprecated-declarations",
            "-Wno-nullability-completeness",
            "-Wno-unknown-attributes",
            *["-I" + str(d) for d in inc],
            "-c",
            f,
            "-o",
            target,
        )
    return target


with ThreadPoolExecutor(JOBS) as pool:
    objs = list(pool.map(compile_one, src))
libs = sorted((OUT / "absl").rglob("libabsl_*.a"))
DEST.mkdir(exist_ok=True, parents=True)
run(
    "em++",
    "-O3",
    "--no-entry",
    "-sSTANDALONE_WASM",
    "-sFILESYSTEM=0",
    "-sALLOW_MEMORY_GROWTH=1",
    "-sINITIAL_MEMORY=33554432",
    "-sSTACK_SIZE=1048576",
    "-sERROR_ON_UNDEFINED_SYMBOLS=1",
    "-sEXPORTED_FUNCTIONS=_malloc,_free,_initialize_reader,_read_span,_result_size",
    *objs,
    *libs,
    "-o",
    DEST / "reader.wasm",
)

(DEST / "reader.wasm").chmod(0o644)
manifest.main()
