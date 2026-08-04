# Copyright (C) 2026 Interpretica Unipessoal Lda
#
# The same shape as any group of the suite: `package_dir`, `package_tests_c`
# and `test_deps` come from the suite's own meson files, which is what gives
# an addon the suite library without having to carry a copy of it.

tests = [
    'seeded_collection',
]

foreach test : tests
    test_exe = test
    test_c = test + '.c'
    package_tests_c += [ test_c ]
    executable(test_exe, test_c, install: true, install_dir: package_dir,
               dependencies: test_deps)
endforeach

install_data(['package.xml'], install_dir: package_dir)
