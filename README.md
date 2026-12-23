# Ghoti.io Runtime-jit

Makes machine code while your program runs. You describe a function step by
step in C, and the library turns it into instructions for the processor that you
can call at once. This is the last stage of a just-in-time (JIT) compiler.

**Want to run scripts?** Start with
[Lang-tang](https://github.com/Ghoti-io/lang-tang) (templates and scripts) or
[Lang-wasm](https://github.com/Ghoti-io/lang-wasm) (WebAssembly) instead. They
use this library for you. It is for people building a language engine, and it
reads no source code of any kind.

It is written in C17, works from C++, and is part of the
[Ghoti.io suite](https://github.com/Ghoti-io/suite).

**Contents:** [A first look](#a-first-look) · [Get it](#get-it) · [What's in the box](#whats-in-the-box) · [How it fits with the other runtime libraries](#how-it-fits-with-the-other-runtime-libraries) · [Good to know](#good-to-know) · [Learn more](#learn-more) · [Platforms](#platforms-and-status) · [Working on Runtime-jit](#working-on-runtime-jit)

## A first look

This program, `show.c`, describes a small function, compiles it and calls it:

```c
#include <ghoti.io/runtime-core/runtime-core.h>
#include <ghoti.io/runtime-jit/runtime-jit.h>
#include <stdio.h>

// Describes this function: triple_plus_one(n) { return n * 3 + 1; }
static GRJIT_Function * describe(void) {
  GRJIT_Builder * b = NULL;
  GRJIT_Function * function = NULL;
  GRJIT_BlockId start;
  GRJIT_VReg n;
  GRJIT_VReg answer;

  if (grjit_builder_create("triple_plus_one", 0, NULL, NULL, &b) == GRJIT_OK
      && grjit_builder_param(b, GRJIT_TYPE_I64, &n) == GRJIT_OK
      && grjit_builder_vreg(b, GRJIT_TYPE_I64, &answer) == GRJIT_OK
      && grjit_builder_block(b, &start) == GRJIT_OK
      && grjit_builder_set_block(b, start) == GRJIT_OK
      && grjit_builder_binary(b, GRJIT_OP_MUL, answer,
             grjit_operand_vreg(n), grjit_operand_imm(3)) == GRJIT_OK
      && grjit_builder_binary(b, GRJIT_OP_ADD, answer,
             grjit_operand_vreg(answer), grjit_operand_imm(1)) == GRJIT_OK
      && grjit_builder_ret(b, grjit_operand_vreg(answer)) == GRJIT_OK
      && grjit_builder_finish(b, &function) == GRJIT_OK) {
    return function;  // Finishing has freed the builder.
  }
  grjit_builder_destroy(b);
  return NULL;
}

int main(void) {
  GRCORE_Group * group = NULL;
  GRCORE_Context * context = NULL;
  GRJIT_Code * code = NULL;
  GRJIT_Function * function = describe();
  char reason[256] = "";
  int status = 1;

  // Every function must pass the verifier before it can be compiled.
  if (!function
      || grjit_function_verify(function, NULL, reason, sizeof reason)
          != GRJIT_OK) {
    fprintf(stderr, "not a valid function: %s\n", reason);
    goto done;
  }

  // The context supplies the memory for the machine code.
  if (grcore_group_create(NULL, NULL, &group) != GRCORE_OK
      || grcore_context_create(group, NULL, &context) != GRCORE_OK) {
    goto done;
  }
  GRJIT_CompileOptions options = {0};
  options.pages = grcore_context_page_provider(context);
  GRJIT_Result result = grjit_compile(&options, function, &code);
  if (result != GRJIT_OK) {
    fprintf(stderr, "could not compile: %s\n", grjit_result_string(result));
    goto done;
  }

  uint64_t arguments[1] = {14};
  uint64_t out[1] = {0};
  if (grjit_code_call(code, context, NULL, arguments, out)
      == GRJIT_EXIT_RETURNED) {
    printf("14 * 3 + 1 is %d\n", (int)out[0]);
    status = 0;
  }

done:
  grjit_code_destroy(code);
  grjit_function_destroy(function);
  if (context) {
    grcore_context_destroy(context);
  }
  if (group) {
    grcore_group_destroy(group);
  }
  return status;
}
```

It prints:

```
14 * 3 + 1 is 43
```

The function is written in a small *intermediate representation* (IR): typed
registers, and blocks of simple operations that end in a branch or a return. An
engine produces the same thing from its own bytecode.

## Get it

Runtime-jit comes with the Ghoti.io suite. Follow the
[suite's instructions](https://github.com/Ghoti-io/suite) to build and install
the libraries, then compile your program with:

```bash
cc -o show show.c $(pkg-config --cflags --libs ghoti.io-runtime-jit-0)
```

The suite's "Use a library in your program" section covers the setup this
command needs.

## What's in the box

`<ghoti.io/runtime-jit/runtime-jit.h>` includes everything.

| I want to... | Header | Start with |
| --- | --- | --- |
| Describe a function | [`builder.h`](include/ghoti.io/runtime-jit/builder.h) | `grjit_builder_create()` |
| See which types and operations there are | [`ir.h`](include/ghoti.io/runtime-jit/ir.h) | `GRJIT_OpKind` |
| Check a function, and read what is wrong with it | [`verify.h`](include/ghoti.io/runtime-jit/verify.h) | `grjit_function_verify()` |
| Print a function as text | [`print.h`](include/ghoti.io/runtime-jit/print.h) | `grjit_function_print()` |
| Compile it | [`backend.h`](include/ghoti.io/runtime-jit/backend.h) | `grjit_compile()` |
| Call it, and see how it ended | [`code.h`](include/ghoti.io/runtime-jit/code.h) | `grjit_code_call()`, `GRJIT_Exit` |
| Let compiled code call my C functions | [`natives.h`](include/ghoti.io/runtime-jit/natives.h) | `GRJIT_NativeTable` |
| Limit the size of what gets compiled | [`limits.h`](include/ghoti.io/runtime-jit/limits.h) | `GRJIT_Limits` |
| Choose which processor features may be used | [`features.h`](include/ghoti.io/runtime-jit/features.h) | `grjit_features_detected()` |

The operations cover 32-bit and 64-bit integers, 32-bit and 64-bit floating
point, memory access, and calls between compiled functions.

Compiled code can also stop part way. It can hand a failed assumption back to an
interpreter, pause where the engine asks, and say where a garbage collector will
find live objects. The [`examples/`](examples/README.md) directory shows a loop,
a failed assumption (a *guard*) and the collector's maps.

## How it fits with the other runtime libraries

| Library | What it adds to a language |
| --- | --- |
| [Runtime-core](https://github.com/Ghoti-io/runtime-core) | Limits, pausing, and the stack of calls a program is in. The other three need it. |
| [Runtime-heap](https://github.com/Ghoti-io/runtime-heap) | Memory for the program's values, with garbage collection |
| **Runtime-jit** (this one) | Turning busy functions into machine code |
| [Runtime-debug](https://github.com/Ghoti-io/runtime-debug) | Breakpoints, stepping and looking at variables |

Runtime-jit takes the memory for its code from a Runtime-core context, so that
context's memory limit covers it. It does not need Runtime-heap.

## Good to know

- **Ask first.** `grjit_backend_available()` is false on platforms the library
  cannot make code for, and `grjit_compile()` then returns
  `GRJIT_ERR_UNSUPPORTED`. Keep an interpreter to fall back on.
- **Verify before you compile.** `grjit_compile()` refuses a function that has
  not passed `grjit_function_verify()`.
- **The verifier checks form, not safety.** It catches a wrong type or a missing
  block. It cannot tell whether an address you load from is a good one.
- **It is a simple compiler.** Every value lives in memory between operations,
  and nothing is optimized. Compiling is quick, and the code is plain.
- **Check how each call ended.** `grjit_code_call()` returns
  `GRJIT_EXIT_RETURNED` only for a normal return. The other endings are in
  `code.h`.
- **Values are passed as 64-bit words,** floating-point ones as their bits.
- **Destroy code before its context,** because its memory came from there.

## Learn more

[Design](documentation/design.md) covers the operations, calls, the platforms and
the limits of the compiler. For the full reference, run `make docs` and open
`docs/html/index.html`.

## Platforms and status

Runtime-jit has not had its first release, so its API can still change. Every
header here is marked `@stability free`, which means to expect changes: build
your program against the exact version you install.

| Platform | State |
| --- | --- |
| Linux on x86-64 | The main platform |
| Linux on arm64 | Makes arm64 code; tested on a real board |
| Windows on x86-64 | Makes code; tested under Wine, not on a real Windows machine |
| macOS, Windows on arm64, anything else | No machine code: `grjit_backend_available()` is false |

## Working on Runtime-jit

Runtime-jit needs [CUtil](https://github.com/Ghoti-io/cutil) for the basics and
[Runtime-core](https://github.com/Ghoti-io/runtime-core), which supplies memory
for code and defines the records that describe it. The suite installs them for
you. The tests also need [GoogleTest](https://github.com/google/googletest) and
files from the WebAssembly test suite. Download those once with
`tools/wasm/fetch.sh`, from the library's directory.

From the directory that holds `suite/` and `libs/`, after a local install:

```bash
export PKG_CONFIG_PATH="$PWD/.local/share/pkgconfig"
make -C libs/runtime-jit test PREFIX="$PWD/.local"
```

| Command | What it does |
| --- | --- |
| `make test` | Runs the tests, the examples and the build checks |
| `make examples` | Builds and runs the examples |
| `make test-asan` | Runs the tests with memory and undefined-behavior checks |
| `make check-planted` | Checks that the tests notice deliberate compiler bugs |
| `make bench` | Runs the benchmarks |
| `make help` | Lists everything else |

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) for the license, and
[COPYING](COPYING) for the GPL text it is written as additional permissions
on top of.

Contributions are not being accepted at this time; see
[CONTRIBUTING.md](CONTRIBUTING.md) for what is useful instead.
