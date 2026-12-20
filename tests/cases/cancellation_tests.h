#pragma once

// ===================== cancellation registry =====================

TEST(cancelNotification_sets_flag_on_matching_request) {
    auto req = std::make_shared<ActiveRequest>();
    {
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active["req-1"] = req;
    }
    handleCancelNotification(json{{"requestId", "req-1"}});
    CHECK(req->cancelled.load());
    {
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active.erase("req-1");
    }
}

TEST(cancelNotification_ignores_unknown_request) {
    auto req = std::make_shared<ActiveRequest>();
    {
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active["req-2"] = req;
    }
    handleCancelNotification(json{{"requestId", "other"}});
    CHECK(!req->cancelled.load());
    {
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active.erase("req-2");
    }
}

TEST(cancelNotification_missing_requestId_is_noop) {
    handleCancelNotification(json::object());
    CHECK(true); // did not throw
}
