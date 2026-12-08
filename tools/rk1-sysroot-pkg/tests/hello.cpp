#include <filesystem>
#include <iostream>
#include <thread>

int main()
{
    bool root_exists = false;
    std::thread worker([&root_exists] { root_exists = std::filesystem::is_directory("/"); });
    worker.join();
    if (!root_exists)
        return 1;
    std::cout << "RK1 C++17: thread and filesystem OK\n";
    return 0;
}
