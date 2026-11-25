project(
    'rustwood-wm',
    'c',
    version: '0.0.1',
    default_options: ['c_std=c17', 'warning_level=3', 'werror=true'],
)
add_project_arguments('-D_POSIX_C_SOURCE=200809L', language: 'c')
xkb = dependency('xkbcommon')
wayland_util = dependency('wayland-server')
inc = include_directories('include', 'third_party/tomlc99')
toml = static_library(
    'tomlc99',
    'third_party/tomlc99/toml.c',
    include_directories: inc,
)
policy = static_library(
    'rustwood-policy',
    ['src/config/config.c', 'src/window/policy.c'],
    include_directories: inc,
    dependencies: [xkb, wayland_util],
)
if get_option('compositor')
    wlr = dependency('wlroots-0.20', version: ['>=0.20.2', '<0.21'])
    wayland = dependency('wayland-server')
    protocols = dependency('wayland-protocols')
    scanner = find_program('wayland-scanner')
    xdg_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml'
    xdg_header = custom_target(
        'xdg-shell-header',
        input: xdg_xml,
        output: 'xdg-shell-protocol.h',
        command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
    )
    compositor_core = static_library(
        'rustwood-core',
        [
            'src/core/server.c',
            'src/output/output.c',
            'src/window/view.c',
            'src/input/keyboard.c',
            'src/input/pointer.c',
            'src/util/log.c',
            xdg_header,
        ],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb],
        c_args: ['-DWLR_USE_UNSTABLE'],
    )
    compositor = executable(
        'rustwood-wm',
        ['src/main.c', xdg_header],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb],
        link_with: [compositor_core, policy, toml],
        c_args: ['-DWLR_USE_UNSTABLE'],
        install: false,
    )
    harness = executable(
        'headless-driver',
        ['tests/headless.c', xdg_header],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb],
        link_with: [compositor_core, policy, toml],
        c_args: ['-DWLR_USE_UNSTABLE'],
        link_args: ['-Wl,--wrap=wlr_xdg_toplevel_set_wm_capabilities'],
    )
    client_header = custom_target(
        'xdg-shell-client-header',
        input: xdg_xml,
        output: 'xdg-shell-client-protocol.h',
        command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
    )
    client_code = custom_target(
        'xdg-shell-client-code',
        input: xdg_xml,
        output: 'xdg-shell-client-protocol.c',
        command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
    )
    client = executable(
        'smoke-client',
        ['tests/client.c', client_header, client_code],
        dependencies: dependency('wayland-client'),
    )
    test('headless-lifecycle', harness, args: ['--lifecycle'], timeout: 30)
    test('headless-paired', harness, args: [client], timeout: 60)
    foreach version : ['1', '2', '4', '5', '6', '7']
        test(
            'headless-paired-v' + version,
            harness,
            args: [client, version],
            timeout: 60,
        )
    endforeach
    test('headless-no-input', harness, args: [client, '--no-input'], timeout: 60)
    foreach version : ['1', '2', '3', '5']
        test(
            'headless-no-input-seat' + version,
            harness,
            args: [client, '--no-input', '--seat-version', version],
            timeout: 60,
        )
        test(
            'headless-input-seat' + version,
            harness,
            args: [client, '--seat-version', version],
            timeout: 60,
        )
    endforeach
    python = find_program('python3')
    test(
        'nested-launcher',
        python,
        args: [files('tests/launcher.py'), compositor],
        timeout: 20,
    )
    test(
        'headless-smoke',
        python,
        args: [files('tests/smoke.py'), compositor, client],
        timeout: 90,
    )
endif
unit = executable(
    'unit-tests',
    'tests/unit.c',
    include_directories: inc,
    dependencies: [xkb, wayland_util],
    link_with: [policy, toml],
)
test('unit', unit, args: [meson.project_source_root() / 'config/default.toml'])
