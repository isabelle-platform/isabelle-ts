# Copyright (C) 2025-2026 Interpretica Unipessoal Lda

sources = [
    'tsapi_evo.c',
    'tsapi_http.c',
    'tsapi_core.c',
    'tsapi_store.c',
    'tsapi_fuzz.c',
]

ts_lib = static_library('ts_lib', sources,
                        dependencies: test_deps,
                        include_directories: lib_dir)