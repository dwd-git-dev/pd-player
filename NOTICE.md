# Third-party notices

PD Player (`pdgo`) pack structure and fixed-point arithmetic were built using the `sf2go`
pack as a starting point. The `sf2go` implementation is from
[`shiibe/open-field-packs`](https://github.com/shiibe/open-field-packs), copyright
(c) 2026 shiibe, and is licensed under the MIT License. Adapted portions remain
under that license. The required notice is reproduced here:

> MIT License
>
> Copyright (c) 2026 shiibe
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

Other projects were consulted as references; no source code or generated output
from them is included:

- **Pure Data** (Miller Puckette and contributors; Standard Improved BSD
  License): `.pd` text format and object behavior. The supported handlers are
  implemented from their DSP behavior. The Pure Data license text is reproduced
  in `LICENSE` (third-party notices, reference only; no Pure Data source code
  copied).
- **WebPd** (sebpiq; LGPL-3.0): graph-compilation approach only.
- **open-field** ([LaP0573/open-field](https://github.com/LaP0573/open-field);
  MIT): pack API, headers, and documentation. The SDK is an external build-time
  dependency and is not included here.
- **Zig** (MIT): the `ziglang` Python package may be used for host compilation;
  it is a local development dependency and is not included here.
