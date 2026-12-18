#include "mindweave/ecosystem/ecosystem_host.hpp"
#include "mindweave/foundation/project_metadata.hpp"

#include <filesystem>
#include <iostream>
#include <string_view>

int main(int argc, char* argv[]) {
    const auto meta = mindweave::foundation::project_metadata();

    if (argc > 1 && std::string_view{argv[1]} == "--version") {
        std::cout << meta.name << " " << meta.version.to_string() << "\n";
        return 0;
    }

    std::filesystem::path data_dir = std::filesystem::temp_directory_path() / "mindweave_host_data";
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view{argv[i]} == "--data-dir") {
            data_dir = argv[i + 1];
        }
    }

    mindweave::ecosystem::EcosystemHost host(data_dir);
    if (auto init = host.initialize(); !init) {
        std::cerr << "MINDWEAVE startup failed: " << init.error().message << "\n";
        return 1;
    }

    const auto report = host.health_report();

    std::cout << meta.name << " " << meta.version.to_string() << "\n"
              << "C++ Standard: " << meta.cpp_standard << "\n"
              << "Platform: " << mindweave::foundation::to_string(meta.platform) << "\n"
              << "Build Type: " << meta.build_type << "\n"
              << "Cipher Suite: " << report.cipher_suite << "\n"
              << "Registered Services: " << report.registered_services << "\n"
              << "Running Services: " << report.running_services << "\n"
              << "Service Graph Valid: " << (report.service_graph_valid ? "yes" : "no") << "\n"
              << "Essential Core Operational: " << (report.essential_core_operational ? "yes" : "no") << "\n"
              << "Audit Integrity Chain Valid: " << (report.audit_chain_valid ? "yes" : "no") << "\n"
              << "Service Bus Health: " << report.service_bus_health << "\n";

    host.shutdown();

    if (!report.service_graph_valid || !report.essential_core_operational ||
        !report.audit_chain_valid || report.service_bus_health != "operational") {
        return 1;
    }
    return 0;
}
