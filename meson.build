project(
    'rustwood-wm',
    'c',
    version: '0.0.1',
    default_options: ['c_std=c17', 'warning_level=3', 'werror=true'],
)
add_project_arguments('-D_POSIX_C_SOURCE=200809L', language: 'c')
xkb = dependency('xkbcommon')
wayland_util = dependency('wayland-server')
math = meson.get_compiler('c').find_library('m')
inc = include_directories('include', 'third_party/tomlc99')
toml = static_library(
    'tomlc99',
    'third_party/tomlc99/toml.c',
    include_directories: inc,
)
policy = static_library(
    'rustwood-policy',
    ['src/config/config.c', 'src/window/policy.c', 'src/window/canvas.c', 'src/core/motion.c'],
    include_directories: inc,
    dependencies: [xkb, wayland_util, math],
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
    layer_header = custom_target(
        'layer-shell-header',
        input: 'protocols/wlr-layer-shell-unstable-v1.xml',
        output: 'wlr-layer-shell-unstable-v1-protocol.h',
        command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
    )
    compositor_core = static_library(
        'rustwood-core',
        [
            'src/core/server.c',
            'src/core/camera.c',
            'src/core/diagnostics.c',
            'src/output/output.c',
            'src/window/view.c',
            'src/window/layer.c',
            'src/input/keyboard.c',
            'src/input/pointer.c',
            'src/util/log.c',
            xdg_header,
            layer_header,
        ],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb, math],
        c_args: ['-DWLR_USE_UNSTABLE'],
    )
    compositor = executable(
        'rustwood-wm',
        ['src/main.c', xdg_header],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb, math],
        link_with: [compositor_core, policy, toml],
        c_args: ['-DWLR_USE_UNSTABLE'],
        install: false,
    )
    harness = executable(
        'headless-driver',
        ['tests/headless.c', xdg_header],
        include_directories: inc,
        dependencies: [wlr, wayland, xkb, math],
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
    layer_client_header = custom_target(
        'layer-shell-client-header',
        input: 'protocols/wlr-layer-shell-unstable-v1.xml',
        output: 'layer-shell-client-protocol.h',
        command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
    )
    layer_client_code = custom_target(
        'layer-shell-client-code',
        input: 'protocols/wlr-layer-shell-unstable-v1.xml',
        output: 'layer-shell-client-protocol.c',
        command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
    )
    client = executable(
        'smoke-client',
        ['tests/client.c', client_header, client_code, layer_client_header, layer_client_code],
        dependencies: dependency('wayland-client'),
    )
    renderer_probe = executable('wlroots-renderer-probe', 'tests/renderer_probe.c',
        dependencies: [wlr, wayland], c_args: ['-DWLR_USE_UNSTABLE'])
    test('wlroots-renderer-probe', renderer_probe, suite: 'driver-diagnostics', timeout: 30)
    test('headless-renderer-fallback', harness, args: ['--renderer-fallback'], timeout: 30)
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
    test('canvas-update', python, args: [files('tests/canvas_update.py'), compositor], timeout: 30)
    test('session-integration', python, args: [files('tests/session.py'), compositor], timeout: 30)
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
    dependencies: [xkb, wayland_util, math],
    link_with: [policy, toml],
)
test('unit', unit, args: [meson.project_source_root() / 'config/default.toml'])
motion_tests = executable('motion-tests', 'tests/motion.c', include_directories: inc,
    dependencies: [xkb, wayland_util, math], link_with: [policy, toml])
test('camera-motion', motion_tests)
