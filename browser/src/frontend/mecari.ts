import type { ReadFile } from "../runtime/assets";

const tables = [
  "romaji.bin",
  "foreign_to_kana.bin",
  "base.bin",
  "rank.bin.gz",
  "corrections.tsv",
  "units.tsv",
];

interface Exports {
  memory: WebAssembly.Memory;
  _initialize(): void;
  malloc(length: number): number;
  free(address: number): void;
  initialize_reader(index: number, ptr: number, size: number): number;
  read_span(ptr: number, size: number): number;
  result_size(): number;
}

/** Single, offline instance per worker. All parameters live in external files. */
export class Mecari {
  private readonly encoder = new TextEncoder();
  private readonly decoder = new TextDecoder("utf-8", { fatal: true });

  private readonly wasm: Exports;

  private constructor(wasm: Exports) {
    this.wasm = wasm;
  }

  static async load(read: ReadFile) {
    // A reactor uses no filesystem. Supply an empty environment and no streams.
    let exports: Exports;
    const { instance } = await WebAssembly.instantiate(
      await read("mecari/reader.wasm"),
      {
        env: { emscripten_notify_memory_growth() {} },
        wasi_snapshot_preview1: {
          environ_sizes_get(count: number, size: number) {
            const view = new DataView(exports.memory.buffer);
            view.setUint32(count, 0, true);
            view.setUint32(size, 0, true);
            return 0;
          },
          environ_get: () => 0,
          fd_close: () => 8,
          fd_write: () => 8,
          clock_time_get(_id: number, _precision: bigint, ptr: number) {
            new DataView(exports.memory.buffer).setBigUint64(
              ptr,
              BigInt(Date.now()) * 1000000n,
              true,
            );
            return 0;
          },
          proc_exit(status: number) {
            throw new Error("Mecari WASM exit " + status);
          },
        },
      },
    );
    exports = instance.exports as unknown as Exports;
    exports._initialize();
    const reader = new Mecari(exports);
    for (const [index, name] of tables.entries()) {
      let data = await read("mecari/" + name);
      if (name.endsWith(".gz")) {
        const stream = new Blob([data])
          .stream()
          .pipeThrough(new DecompressionStream("gzip"));
        data = new Uint8Array(await new Response(stream).arrayBuffer());
      }
      // Keep storage for C++ views until the instance is garbage collected.
      if (!exports.initialize_reader(index, reader.put(data), data.byteLength))
        throw new Error("Invalid Mecari data: " + name);
    }
    return reader;
  }

  private put(data: Uint8Array) {
    const address = this.wasm.malloc(Math.max(1, data.byteLength));
    if (!address) throw new Error("Mecari WASM allocation failed");
    new Uint8Array(this.wasm.memory.buffer, address, data.byteLength).set(data);
    return address;
  }

  read(span: string) {
    const input = this.encoder.encode(span);
    const ptr = this.put(input);
    try {
      const out = this.wasm.read_span(ptr, input.byteLength);
      return this.decoder.decode(
        new Uint8Array(this.wasm.memory.buffer, out, this.wasm.result_size()),
      );
    } finally {
      this.wasm.free(ptr);
    }
  }
}
