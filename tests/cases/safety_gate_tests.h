#pragma once

// ===================== Destructive-command safety gate =====================

static const char* kGateCwd = "/d/mycode/proj";

TEST(safetyGate_allows_plain_commands) {
    CHECK(gateCommandRisk("echo hi", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("cmake --build .", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("git status", "", kGateCwd).out == GateAllow);
}

TEST(safetyGate_allows_rm_inside_working_directory) {
    CHECK(gateCommandRisk("rm -rf build", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("rm -rf build/*", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("rm file.txt", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("chmod 755 script.sh", "", kGateCwd).out == GateAllow);
}

TEST(safetyGate_allows_null_device_redirection) {
    CHECK(gateCommandRisk("echo hi > /dev/null", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("cmd 2>/dev/null", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("cmd > /dev/null 2>&1", "", kGateCwd).out == GateAllow);
}

TEST(safetyGate_denis_catastrophic_rm_targets) {
    CHECK(gateCommandRisk("rm -rf /", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /*", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf C:\\", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /etc", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm /etc/passwd", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /dev/sda", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /home", "", kGateCwd).out == GateDeny);
}

TEST(safetyGate_denis_credential_paths) {
    CHECK(gateCommandRisk("rm -rf ~/.ssh/id_rsa", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /c/users/x/.gnupg", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("echo x > /d/mycode/proj/.ssh/config",
                          "", kGateCwd).out == GateDeny);
}

TEST(safetyGate_denis_catastrophic_redirections) {
    CHECK(gateCommandRisk("echo hi > /etc/passwd", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("echo hi >> /etc/passwd", "", kGateCwd).out == GateDeny);
}

TEST(safetyGate_confirms_destructive_outside_working_directory) {
    CHECK(gateCommandRisk("rm -rf ../outside", "", kGateCwd).out == GateReflect);
    CHECK(gateCommandRisk("rm -rf /e/other-data", "", kGateCwd).out == GateReflect);
    CHECK(gateCommandRisk("echo hi > /e/other-data/log.txt",
                           "", kGateCwd).out == GateReflect);
}

TEST(safetyGate_substantive_justification_allows_outside) {
    const std::string why =
        "Cleaning requested build artifakes from the parent directory";
    CHECK(gateCommandRisk("rm -rf ../outside", why, kGateCwd).out == GateAllow);
    // Too short is not substantive.
    CHECK(gateCommandRisk("rm -rf ../outside", "oops", kGateCwd).out == GateReflect);
}

TEST(safetyGate_deny_survives_justification) {
    const std::string why =
        "User asked to remove the entire system directory tree";
    CHECK(gateCommandRisk("rm -rf /", why, kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("rm -rf /etc", why, kGateCwd).out == GateDeny);
}

TEST(safetyGate_denis_always_denied_system_commands) {
    CHECK(gateCommandRisk("mkfs /dev/sda1", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("format c:", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("bootcfg /c", "", kGateCwd).out == GateDeny);
}

TEST(safetyGate_denis_recursive_ownership_and_find_delete_on_root) {
    CHECK(gateCommandRisk("chmod -R 777 /", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("chown -R nobody /etc", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("find / -delete", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("find /etc -exec rm -rf {} \\;",
                           "", kGateCwd).out == GateDeny);
}

TEST(safetyGate_confirms_unexpanded_variable_targets) {
    CHECK(gateCommandRisk("rm -rf $UNKNOWN_THING/build", "", kGateCwd).out == GateReflect);
}

TEST(safetyGate_ignores_quoted_examples_and_here_docs) {
    CHECK(gateCommandRisk("git commit -m \"rm -rf /\"", "", kGateCwd).out == GateAllow);
    CHECK(gateCommandRisk("echo 'rm -rf /etc'", "", kGateCwd).out == GateAllow);
    const std::string heredoc = "cat <<EOF\nrm -rf /\nEOF\n";
    CHECK(gateCommandRisk(heredoc, "", kGateCwd).out == GateAllow);
}

TEST(safetyGate_denis_nested_command_chain) {
    CHECK(gateCommandRisk("echo ok && rm -rf /", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("echo ok; rm -rf /etc", "", kGateCwd).out == GateDeny);
    CHECK(gateCommandRisk("echo ok | rm -rf /", "", kGateCwd).out == GateDeny);
}
