# Copyright (C) 2026 Interpretica Unipessoal Lda

tests = [
    'prologue',
    'epilogue',
    'login',
    'session',
    'otp',
    'cookie',
    'revocation',
    'role_flags',
    'identity_confusion',
    'registration',
    'otp_lifecycle',
    'user_exposure',
    'admin_otp_write',
    'profile_round_trip',
    'oauth_config',
    'oauth_flow',
    'ldap_config',
    'form_size',
]

foreach test : tests
    test_exe = test
    test_c = test + '.c'
    package_tests_c += [ test_c ]
    executable(test_exe, test_c, install: true, install_dir: package_dir,
               dependencies: test_deps)
endforeach

install_data(['package.xml'], install_dir: package_dir)
