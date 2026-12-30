add_executable(doc main.cpp)

target_link_libraries(doc PRIVATE
    SDL3::SDL3-shared
    gs2_devices_ensoniq
)

add_executable(doc_accuracy accuracy.cpp)
target_link_libraries(doc_accuracy PRIVATE gs2_devices_ensoniq)
add_test(NAME doc_accuracy COMMAND doc_accuracy)
