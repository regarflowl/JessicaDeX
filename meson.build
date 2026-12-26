project('scrcpy', 'c', 'cpp',
        version: '5.2',
        meson_version: '>= 0.56',
        default_options: [
            'c_std=c11',
            'cpp_std=c++17',
            'warning_level=2',
            'b_ndebug=if-release',
        ])

add_project_arguments('-Wmissing-prototypes', language: 'c')
add_project_arguments('-Wno-unused-parameter', language: 'cpp')

if get_option('compile_app')
    subdir('app')
endif

if get_option('compile_server')
    subdir('server')
endif
