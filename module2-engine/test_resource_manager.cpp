#include <cassert>
#include <iostream>

#include "resource_manager.hpp"

int main() {
    using exchange::DeadlockMode;
    using exchange::Decision;
    using exchange::ResourceManager;

    ResourceManager banker(4, DeadlockMode::Banker);
    assert(banker.request(1, 0, 1) == Decision::Granted);
    assert(banker.request(2, 0, 2) == Decision::Waiting);
    banker.release(1);
    assert(banker.request(2, 0, 2) == Decision::Granted);
    banker.release(2);

    ResourceManager detector(4, DeadlockMode::Detection);
    assert(detector.request_resources(1, {0}) == Decision::Granted);
    assert(detector.request_resources(2, {3}) == Decision::Granted);
    assert(detector.request_resources(1, {0, 3}) == Decision::Waiting);
    assert(detector.request_resources(2, {3, 0}) == Decision::Aborted);
    assert(detector.request_resources(1, {0, 3}) == Decision::Granted);
    detector.release(1);

    std::cout << "PASS: Banker wait and release, wait-for cycle and victim abort\n";
}
