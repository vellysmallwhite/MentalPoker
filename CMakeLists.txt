cmake_minimum_required(VERSION 3.28)

project(MentalPoker VERSION 0.1.0 LANGUAGES CXX)

include(CTest)

option(
    MENTALPOKER_ENABLE_ASAN_UBSAN
    "Enable AddressSanitizer and UndefinedBehaviorSanitizer"
    OFF
)
option(MENTALPOKER_BUILD_LEGACY "Build the legacy v1 smoke target" ON)
option(MENTALPOKER_BUILD_V2 "Build Protocol v2 core libraries" ON)
option(MENTALPOKER_BUILD_FUZZERS "Build Clang libFuzzer decoder targets" OFF)

function(mentalpoker_enable_warnings target)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Wpedantic;-Werror>
    )
endfunction()

function(mentalpoker_enable_sanitizers target)
    if(MENTALPOKER_ENABLE_ASAN_UBSAN)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
            target_compile_options(${target} PRIVATE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
            )
            target_link_options(${target} PRIVATE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
            )
        else()
            message(FATAL_ERROR "ASan/UBSan requires GCC or Clang")
        endif()
    endif()
endfunction()

if(MENTALPOKER_BUILD_LEGACY)
    find_package(Boost REQUIRED COMPONENTS system thread)
    find_package(Threads REQUIRED)
    find_package(jsoncpp CONFIG REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GMP REQUIRED IMPORTED_TARGET gmp)
    pkg_check_modules(GMPXX REQUIRED IMPORTED_TARGET gmpxx)

    add_executable(legacy_v1_smoke
        src/main.cpp
        src/application/EventQueue.cpp
        src/application/GameEngine.cpp
        src/application/MembershipList.cpp
        src/network/Consensus.cpp
        src/network/NetworkManager.cpp
        src/utils/CryptoUtils.cpp
    )

    set_target_properties(legacy_v1_smoke PROPERTIES
        CXX_EXTENSIONS OFF
        OUTPUT_NAME mental-poker-legacy
    )

    target_compile_features(legacy_v1_smoke PRIVATE cxx_std_20)

    target_include_directories(legacy_v1_smoke PRIVATE
        "${PROJECT_SOURCE_DIR}/src/application"
        "${PROJECT_SOURCE_DIR}/src/network"
        "${PROJECT_SOURCE_DIR}/src/utils"
    )

    target_compile_options(legacy_v1_smoke PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Wpedantic>
    )

    target_link_libraries(legacy_v1_smoke PRIVATE
        Boost::system
        Boost::thread
        JsonCpp::JsonCpp
        PkgConfig::GMP
        PkgConfig::GMPXX
        Threads::Threads
    )

    mentalpoker_enable_sanitizers(legacy_v1_smoke)

    if(BUILD_TESTING)
        add_test(
            NAME legacy_v1_missing_environment
            COMMAND
                "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:legacy_v1_smoke>"
                -P "${PROJECT_SOURCE_DIR}/cmake/AssertMissingEnvironment.cmake"
        )
    endif()

    install(TARGETS legacy_v1_smoke RUNTIME DESTINATION bin)
endif()

if(MENTALPOKER_BUILD_V2)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)

    add_library(mpv2_protocol STATIC
        src/protocol/v2/CanonicalDecoder.cpp
        src/protocol/v2/CanonicalEncoder.cpp
        src/protocol/v2/DomainHash.cpp
        src/protocol/v2/EpochConfig.cpp
        src/protocol/v2/PokerPayload.cpp
    )
    target_compile_features(mpv2_protocol PUBLIC cxx_std_20)
    set_target_properties(mpv2_protocol PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(mpv2_protocol PUBLIC "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(mpv2_protocol PRIVATE PkgConfig::SODIUM)
    mentalpoker_enable_warnings(mpv2_protocol)
    mentalpoker_enable_sanitizers(mpv2_protocol)

    add_library(mpv2_identity STATIC
        src/identity/ApplicationSigner.cpp
        src/identity/BindingValidator.cpp
        src/identity/ReplayProtector.cpp
    )
    target_compile_features(mpv2_identity PUBLIC cxx_std_20)
    set_target_properties(mpv2_identity PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(mpv2_identity PUBLIC "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(mpv2_identity PUBLIC mpv2_protocol PRIVATE PkgConfig::SODIUM)
    mentalpoker_enable_warnings(mpv2_identity)
    mentalpoker_enable_sanitizers(mpv2_identity)

    add_library(mpv2_poker STATIC
        src/poker/BettingRules.cpp
        src/poker/CardLayout.cpp
        src/poker/HandEvaluator.cpp
        src/poker/PokerCommand.cpp
        src/poker/PokerStateMachine.cpp
        src/poker/PotCalculator.cpp
        src/poker/StateCodec.cpp
    )
    target_compile_features(mpv2_poker PUBLIC cxx_std_20)
    set_target_properties(mpv2_poker PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(mpv2_poker PUBLIC "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(mpv2_poker PUBLIC mpv2_protocol)
    mentalpoker_enable_warnings(mpv2_poker)
    mentalpoker_enable_sanitizers(mpv2_poker)

    foreach(v2_library IN ITEMS mpv2_protocol mpv2_identity mpv2_poker)
        get_target_property(v2_links ${v2_library} LINK_LIBRARIES)
        foreach(forbidden_dependency IN ITEMS Boost JsonCpp GMP legacy_v1_smoke)
            string(FIND "${v2_links}" "${forbidden_dependency}" forbidden_position)
            if(NOT forbidden_position EQUAL -1)
                message(FATAL_ERROR
                    "${v2_library} must not link ${forbidden_dependency}: ${v2_links}"
                )
            endif()
        endforeach()
    endforeach()

    if(MENTALPOKER_BUILD_FUZZERS)
        if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            message(FATAL_ERROR "MENTALPOKER_BUILD_FUZZERS requires Clang libFuzzer")
        endif()
        target_compile_options(mpv2_protocol PRIVATE
            -fsanitize=fuzzer-no-link,address,undefined
            -fno-omit-frame-pointer
        )
        target_compile_options(mpv2_poker PRIVATE
            -fsanitize=fuzzer-no-link,address,undefined
            -fno-omit-frame-pointer
        )
        foreach(decoder IN ITEMS command envelope epoch)
            set(fuzz_corpus_dir "${CMAKE_CURRENT_BINARY_DIR}/fuzz-corpus/${decoder}")
            file(MAKE_DIRECTORY "${fuzz_corpus_dir}")
            file(COPY "${PROJECT_SOURCE_DIR}/tests/fuzz/corpus/${decoder}/"
                DESTINATION "${fuzz_corpus_dir}"
            )
            add_executable(mpv2_fuzz_${decoder}_decoder
                "tests/fuzz/fuzz_${decoder}_decoder.cpp"
            )
            target_compile_features(mpv2_fuzz_${decoder}_decoder PRIVATE cxx_std_20)
            target_link_libraries(mpv2_fuzz_${decoder}_decoder PRIVATE mpv2_protocol)
            target_compile_options(mpv2_fuzz_${decoder}_decoder PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer
            )
            target_link_options(mpv2_fuzz_${decoder}_decoder PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer
            )
            if(BUILD_TESTING)
                add_test(
                    NAME "mpv2.fuzz_${decoder}_smoke"
                    COMMAND
                        "$<TARGET_FILE:mpv2_fuzz_${decoder}_decoder>"
                        -runs=1000
                        "${fuzz_corpus_dir}"
                )
            endif()
        endforeach()

        foreach(poker_decoder IN ITEMS state poker_payload)
            set(fuzz_corpus_dir
                "${CMAKE_CURRENT_BINARY_DIR}/fuzz-corpus/${poker_decoder}"
            )
            file(MAKE_DIRECTORY "${fuzz_corpus_dir}")
            file(COPY "${PROJECT_SOURCE_DIR}/tests/fuzz/corpus/${poker_decoder}/"
                DESTINATION "${fuzz_corpus_dir}"
            )
            add_executable(
                "mpv2_fuzz_${poker_decoder}_decoder"
                "tests/fuzz/fuzz_${poker_decoder}_decoder.cpp"
            )
            target_compile_features(
                "mpv2_fuzz_${poker_decoder}_decoder" PRIVATE cxx_std_20
            )
            target_link_libraries(
                "mpv2_fuzz_${poker_decoder}_decoder" PRIVATE mpv2_poker
            )
            target_compile_options(
                "mpv2_fuzz_${poker_decoder}_decoder" PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer
            )
            target_link_options(
                "mpv2_fuzz_${poker_decoder}_decoder" PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer
            )
            if(BUILD_TESTING)
                add_test(
                    NAME "mpv2.fuzz_${poker_decoder}_smoke"
                    COMMAND
                        "$<TARGET_FILE:mpv2_fuzz_${poker_decoder}_decoder>"
                        -runs=1000
                        "${fuzz_corpus_dir}"
                )
            endif()
        endforeach()
    endif()

    if(BUILD_TESTING)
        find_package(Catch2 3 CONFIG REQUIRED)
        find_package(jsoncpp CONFIG REQUIRED)
        find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
        include(Catch)
        include(FetchContent)

        if(NOT MENTALPOKER_BUILD_FUZZERS)
            set(RC_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
            set(RC_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(
                rapidcheck
                GIT_REPOSITORY https://github.com/emil-e/rapidcheck.git
                GIT_TAG 6e8dadfdafa3a74eabb52ead87f8787f72eccd0b
                GIT_SHALLOW FALSE
                GIT_SUBMODULES ""
                EXCLUDE_FROM_ALL
            )
            FetchContent_MakeAvailable(rapidcheck)
        endif()

        set(mpv2_test_exclude_from_all)
        if(MENTALPOKER_BUILD_FUZZERS)
            set(mpv2_test_exclude_from_all EXCLUDE_FROM_ALL)
        endif()

        add_library(mpv2_fake_card_source STATIC EXCLUDE_FROM_ALL
            tests/unit/poker/FakeCardSource.cpp
        )
        target_compile_features(mpv2_fake_card_source PUBLIC cxx_std_20)
        target_include_directories(mpv2_fake_card_source PUBLIC
            "${PROJECT_SOURCE_DIR}/tests/unit/poker"
        )
        target_link_libraries(mpv2_fake_card_source PUBLIC mpv2_poker)
        mentalpoker_enable_warnings(mpv2_fake_card_source)
        mentalpoker_enable_sanitizers(mpv2_fake_card_source)

        add_executable(mpv2_unit_tests ${mpv2_test_exclude_from_all}
            tests/unit/v2/test_identity.cpp
            tests/unit/v2/test_protocol.cpp
        )
        target_compile_features(mpv2_unit_tests PRIVATE cxx_std_20)
        target_include_directories(mpv2_unit_tests PRIVATE
            "${PROJECT_SOURCE_DIR}/tests/unit/v2"
        )
        target_link_libraries(mpv2_unit_tests PRIVATE
            mpv2_identity
            Catch2::Catch2WithMain
        )
        mentalpoker_enable_warnings(mpv2_unit_tests)
        mentalpoker_enable_sanitizers(mpv2_unit_tests)
        catch_discover_tests(mpv2_unit_tests TEST_PREFIX "mpv2.")

        add_executable(mpv2_poker_unit_tests ${mpv2_test_exclude_from_all}
            tests/unit/poker/test_betting_pots.cpp
            tests/unit/poker/test_card_evaluator.cpp
            tests/unit/poker/test_poker_fsm.cpp
            tests/unit/poker/test_poker_payload.cpp
            tests/unit/poker/test_state_codec.cpp
        )
        target_compile_features(mpv2_poker_unit_tests PRIVATE cxx_std_20)
        target_include_directories(mpv2_poker_unit_tests PRIVATE
            "${PROJECT_SOURCE_DIR}/tests/unit/poker"
        )
        target_link_libraries(mpv2_poker_unit_tests PRIVATE
            mpv2_fake_card_source
            Catch2::Catch2WithMain
        )
        mentalpoker_enable_warnings(mpv2_poker_unit_tests)
        mentalpoker_enable_sanitizers(mpv2_poker_unit_tests)
        catch_discover_tests(mpv2_poker_unit_tests TEST_PREFIX "mpv2.poker.")

        if(NOT MENTALPOKER_BUILD_FUZZERS)
            add_executable(mpv2_poker_property_tests
                tests/unit/poker/test_poker_properties.cpp
            )
            target_compile_features(mpv2_poker_property_tests PRIVATE cxx_std_20)
            target_include_directories(mpv2_poker_property_tests PRIVATE
                "${PROJECT_SOURCE_DIR}/tests/unit/poker"
            )
            target_link_libraries(mpv2_poker_property_tests PRIVATE
                mpv2_fake_card_source
                rapidcheck
                Catch2::Catch2WithMain
            )
            mentalpoker_enable_warnings(mpv2_poker_property_tests)
            mentalpoker_enable_sanitizers(mpv2_poker_property_tests)
            catch_discover_tests(
                mpv2_poker_property_tests
                TEST_PREFIX "mpv2.poker.property."
                PROPERTIES
                    ENVIRONMENT "RC_PARAMS=seed=20260825 max_success=100"
            )
        endif()

        add_executable(mpv2_vector_cpp ${mpv2_test_exclude_from_all}
            tests/vectors/cpp_vector_runner.cpp
        )
        target_compile_features(mpv2_vector_cpp PRIVATE cxx_std_20)
        target_link_libraries(mpv2_vector_cpp PRIVATE
            mpv2_poker
            JsonCpp::JsonCpp
            PkgConfig::SODIUM
        )
        mentalpoker_enable_warnings(mpv2_vector_cpp)
        mentalpoker_enable_sanitizers(mpv2_vector_cpp)

        find_program(CARGO_EXECUTABLE cargo REQUIRED)
        set(MPV2_RUST_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo")
        set(mpv2_rust_all)
        if(NOT MENTALPOKER_BUILD_FUZZERS)
            set(mpv2_rust_all ALL)
        endif()
        add_custom_target(mpv2_vector_rust ${mpv2_rust_all}
            COMMAND
                "${CARGO_EXECUTABLE}" build --locked
                --manifest-path "${PROJECT_SOURCE_DIR}/Cargo.toml"
                --target-dir "${MPV2_RUST_TARGET_DIR}"
                --bin mpv2-vector-rust
            BYPRODUCTS "${MPV2_RUST_TARGET_DIR}/debug/mpv2-vector-rust"
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            VERBATIM
        )
        add_test(
            NAME mpv2.cross_language_vectors
            COMMAND
                "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/vectors/compare_vectors.py"
                --vectors "${PROJECT_SOURCE_DIR}/tests/vectors/protocol_v2.json"
                --cpp "$<TARGET_FILE:mpv2_vector_cpp>"
                --rust "${MPV2_RUST_TARGET_DIR}/debug/mpv2-vector-rust"
        )
    endif()
endif()
