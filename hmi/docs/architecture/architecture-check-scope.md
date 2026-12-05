# Architecture check scope and reviewed baseline — #75

The architecture checker is a conservative static policy for this repository,
not a CMake interpreter or the complete ESP-IDF generated link graph.
Each project component uses one literal idf_component_register invocation.
Dependency and include-directory entries must be literal and local; source-list
variables are allowed. Literal semicolon-separated lists are expanded.
Opaque dependency variables, multiple registration calls and common indirect
CMake include/link mutations are rejected rather than ignored. If a new
component requires richer CMake behavior, extend the checker and review the
policy first. The checker scans all project source/include edges (including
conditional source files); it does not evaluate arbitrary macros, external
managed-component internals or generated headers.

The reviewed production baseline is empty. The repository CLI refuses a
nonempty baseline; adding exceptions now requires an explicit reviewed policy
change, not just a JSON entry. The reusable check API still supports synthetic
baseline tests and checks stale entries. As with other CI source, changes to
the checker or rules require review; this is not an immutable security policy.

Host tests exercise opaque dependency variables, literal lists, malformed and
multiple calls, indirect dependency mutations, and baseline growth. The
existing actual-tree and synthetic forbidden-edge tests remain active.
