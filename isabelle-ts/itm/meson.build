# Copyright (C) 2026 Interpretica Unipessoal Lda

tests = [
    'prologue',
    'epilogue',
    'crud',
    'list_query',
    'filter_guard',
    'id_spoofing',
    'malformed_query',
    'concurrency',
    'data_fidelity',
    'list_ids',
    'list_edges',
    'broken_body',
]

foreach test : tests
    test_exe = test
    test_c = test + '.c'
    package_tests_c += [ test_c ]
    executable(test_exe, test_c, install: true, install_dir: package_dir,
               dependencies: test_deps)
endforeach

install_data(['package.xml'], install_dir: package_dir)
