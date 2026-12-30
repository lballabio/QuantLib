# Platform-specific flags and settings
if (WIN32)
    # Keep windows.h from defining min and max as macros.  Not under MSVC below:
    # that is false for clang++ and MinGW, which use the same header.
    add_compile_definitions(NOMINMAX)
endif()

if (MSVC)
    # See cmake policy CMP00091
    # One of "MultiThreaded", "MultiThreadedDebug", "MultiThreadedDLL", "MultiThreadedDebugDLL"
    if (NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
        set(CMAKE_MSVC_RUNTIME_LIBRARY
            "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()

    # Export all symbols so MSVC can populate the .lib and .dll
    if (BUILD_SHARED_LIBS)
        # Temp: disable DLL builds on MSVC
        message(FATAL_ERROR
            "Shared library (DLL) builds for QuantLib on MSVC are not supported")
        set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
    endif()

    # /wd4267
    # Suppress warnings: assignment of 64-bit value to 32-bit QuantLib::Integer (x64).
    # There are several hundred such narrowing conversions, most of them at call
    # boundaries into public Integer/Natural parameters, so removing them would
    # mean changing the public API.
    # The Visual Studio projects get the same suppression from the #pragma in
    # ql/config.msvc.hpp instead; a cmake build never includes that header, since
    # CMakeLists.txt sets QL_HAVE_CONFIG_H and thus selects the generated
    # ql/config.hpp.  The two are not redundant.

    # /utf-8
    # The sources are UTF-8 (author names in the licence headers, mathematical
    # symbols in the documentation).  Tell MSVC so, rather than suppressing
    # C4819 "The file contains a character that cannot be represented in the
    # current code page".  There are no non-ASCII narrow string literals left,
    # so setting the execution character set along with the source one has no
    # effect on the generated code.

    # /w34127
    # Enable warning under W3: conditional expression is constant

    # /w34702
    # Enable warning under W3: unreachable code

    # /w35262
    # Enable warning under W3: implicit fall-through occurs here; are you missing a break statement?

    add_compile_options(/wd4267 /utf-8 /w34127 /w34702 /w35262)

    # Two C++17 deprecations reach us from boost, which we still support back
    # to 1.58:
    #  - std::iterator, which older boost::ublas derives its iterators from
    #    (included e.g. through ql/math/matrixutilities/sparsematrix.hpp);
    #  - the old std::allocator members, which older boost::unordered uses
    #    (exercised by test-suite/timeseries.cpp).
    # Silence those two rather than all of them: a blanket
    # _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS would also hide any deprecated
    # construct we introduced ourselves.
    add_compile_definitions(
        _SILENCE_CXX17_ITERATOR_BASE_CLASS_DEPRECATION_WARNING
        _SILENCE_CXX17_OLD_ALLOCATOR_MEMBERS_DEPRECATION_WARNING)
endif()
