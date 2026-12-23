# Managed CA store check

`catest.c` links the Win32s build's `KCa.c`, `KEntropy.c` and wolfSSL objects (from `build/win32s/obj`) and verifies two
certificates after `KLoadRoots(ctx, managed = 1)`:

- without `CACERT.PEM` next to it: a Mozilla root from the built-in snapshot verifies, a leaf signed by a test CA does not;
- with a `CACERT.PEM` that holds only the test CA: the leaf verifies, the Mozilla root does not.

So a `CACERT.PEM` replaces the built-in snapshot. Make the test CA and leaf with OpenSSL (`openssl req -x509 ...`,
`openssl x509 -req ...`), take the first certificate of `third_party/rootca.der` (2-byte length, then DER) as
`mozroot.der`, then run `catest 0` without and `catest 1` with `CACERT.PEM`. The exit code is the number of failures.
