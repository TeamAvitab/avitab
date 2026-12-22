# Offline TCAS regression tests

After configuring a debug build:

```sh
cmake --build build/debug --target avitab_tcas_test
ctest --test-dir build/debug -R '^tcas_' --output-on-failure
```

The tests compile the production `XPlaneSimDriver`, `DataCache` and
`DataRefExport`, link the real AviTab core, and replace only XPLM entry points
and the UI surface. They invoke the callback actually registered with
`XPLMCreateFlightLoop`, without accessing X-Plane, graphics, or the network.

Cases cover matching, short and empty arrays, shorter reads than size queries,
invalid provider sizes/read counts, signed aircraft counts, the legacy path,
callback exception containment, log throttling and recovery on later frames.
The existing contiguous-prefix TCAS interpretation is preserved; sparse target
slot discovery is outside this change. Simulator acceptance remains separate.
