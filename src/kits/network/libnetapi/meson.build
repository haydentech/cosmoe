# libnetapi - Network API shared library

libnetapi_sources = files(
    'AbstractSocket.cpp',
    'Certificate.cpp',
    'DatagramSocket.cpp',
	'DynamicBuffer.cpp',
	'DriverSettingsMessageAdapter.cpp',
    'NetEndpoint.cpp',
    'NetAddress.cpp',
    'NetBuffer.cpp',
    'NetDebug.cpp',
    'NetworkAddress.cpp',
    'NetworkAddressResolver.cpp',
    'NetworkDevice.cpp',
    'NetworkInterface.cpp',
    'NetworkRoster.cpp',
    #'NetworkRoute.cpp',
    'NetworkSettings.cpp',
    'ProxySecureSocket.cpp',
    'SecureSocket.cpp',
    'Socket.cpp',
    'notifications.cpp',
)

libnetapi_inc = include_directories('.')

# BNetworkRoute reads the routing table from /proc on Linux and sysctl on FreeBSD
if host_machine.system() == 'linux' or host_machine.system() == 'freebsd' or host_machine.system() == 'darwin'
    libnetapi_sources += files('NetworkRoute.cpp')
elif host_machine.system() == 'windows'
    libnetapi_sources += files('NetworkRoute.cpp')
endif

# Check for OpenSSL
dep_openssl = dependency('openssl', version: '>= 1.1.0', required: false)

libnetapi_cpp_args = []
libnetapi_deps = [dep_libbe]

# Add Windows socket library
if host_machine.system() == 'windows'
    libnetapi_deps += meson.get_compiler('cpp').find_library('ws2_32')
    libnetapi_deps += meson.get_compiler('cpp').find_library('iphlpapi')
endif

if dep_openssl.found()
    libnetapi_cpp_args += [
        '-DOPENSSL_ENABLED',
        '-DOPENSSL_API_COMPAT=10101',
        '-DOPENSSL_NO_DEPRECATED=1'
    ]
    libnetapi_deps += dep_openssl
endif

lib_libnetapi = shared_library(
    'bnetapi',
    libnetapi_sources,
    include_directories: [common_inc, libnetapi_inc],
    dependencies: libnetapi_deps,
    cpp_args: libnetapi_cpp_args,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('libdir'),
    version: version_cosmoe,
    soversion: '0',
)

dep_libnetapi = declare_dependency(
    link_with: lib_libnetapi,
    include_directories: [common_inc, libnetapi_inc],
    dependencies: libnetapi_deps,
)
