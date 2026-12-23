# Copyright (C) 2026 Interpretica Unipessoal Lda

tests = [
    'prologue',
    'epilogue',
    'settings',
    'secrets',
    'secret_roundtrip',
    'secret_fields',
    'replacement',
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
