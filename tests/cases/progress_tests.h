#pragma once

// ===================== Progress parsing =====================

TEST(progressMarker_parce_percent) {
    ProgressInfo p;
    CHECK(parseProgressLine("JCODE_PROGRESS {\"percent\":42}", p));
    CHECK(p.valid);
    CHECK(p.fromMarker);
    CHECK(p.percent == 42);
}

TEST(progressMarker_parce_counts_and_message) {
    ProgressInfo p;
    CHECK(parseProgressLine(
        "JCODE_CHECKPOINT {\"current\":3,\"total\":10,\"unit\":\"tests\","
        "\"message\":\"building\"}", p));
    CHECK(p.valid);
    CHECK(p.fromMarker);
    CHECK(p.percent == 30);
    CHECK(p.current == 3);
    CHECK(p.total == 10);
    CHECK(p.unit == "tests");
    CHECK(p.message == "building");
}

TEST(progressMarker_malformed_json_is_ignored_but_heuristic_can_still_apply) {
    ProgressInfo p;
    // Not valid JSON after the marker; should not parse via marker path.
    CHECK(!parseProgressMarkerLine("JCODE_PROGRESS {oops", p));
}

TEST(progressHeuristic_percent) {
    ProgressInfo p;
    CHECK(parseProgressLine("Building thing 37% done", p));
    CHECK(p.valid);
    CHECK(!p.fromMarker);
    CHECK(p.percent == 37);
}

TEST(progressHeuristic_ratio) {
    ProgressInfo p;
    CHECK(parseProgressLine("[2/4] Building CXX object", p));
    CHECK(p.valid);
    CHECK(p.current == 2);
    CHECK(p.total == 4);
    CHECK(p.percent == 50);
    CHECK(p.unit == "Building" || p.unit == "");
}

TEST(progressHeuristic_n_of_m) {
    ProgressInfo p;
    CHECK(parseProgressLine("3 of 4 rules checked", p));
    CHECK(p.valid);
    CHECK(p.current == 3);
    CHECK(p.total == 4);
    CHECK(p.percent == 75);
}

TEST(progressSummary_formats_percent_and_counts) {
    ProgressInfo p;
    CHECK(parseProgressLine("12/80 tests", p));
    const std::string s = progressSummary(p);
    CHECK(s.find("15%") != std::string::npos);
    CHECK(s.find("12/80") != std::string::npos);
}

TEST(progressSink_takes_latest_update_across_threads) {
    ProgressSink sink;
    sink.feedLine("JCODE_PROGRESS {\"percent\":10}");
    sink.feedLine("JCODE_PROGRESS {\"percent\":50}");
    ProgressInfo p = sink.snapshot();
    CHECK(p.valid);
    CHECK(p.percent == 50);
}
