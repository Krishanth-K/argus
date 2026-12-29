#include <gtest/gtest.h>

#include "faceid/protocol.hpp"

using faceid::proto::AuthResult;
using faceid::proto::Message;

TEST(Protocol, FormatAuthRequest) {
    const Message m{
        FACEID_VERB_AUTH,
        {{"user", "alice"}, {"service", "sudo"}, {"timeout_ms", "4000"}, {"require_ir", "1"}}};
    const auto line = faceid::proto::format(m);
    ASSERT_TRUE(line);
    // std::map orders keys alphabetically.
    EXPECT_EQ(*line, "FACEID/1 AUTH require_ir=1 service=sudo timeout_ms=4000 user=alice\n");
}

TEST(Protocol, RoundTrip) {
    const Message m{FACEID_VERB_OK,
                    {{"result", "match"}, {"score", "0.712"}, {"elapsed_ms", "812"}}};
    const auto line = faceid::proto::format(m);
    ASSERT_TRUE(line);
    EXPECT_EQ(faceid::proto::parse(*line), m);
}

TEST(Protocol, VerbWithoutFields) {
    const auto m = faceid::proto::parse("FACEID/1 STATUS\n");
    ASSERT_TRUE(m);
    EXPECT_EQ(m->verb, "STATUS");
    EXPECT_TRUE(m->fields.empty());
}

TEST(Protocol, RejectsBadInput) {
    using faceid::proto::parse;
    EXPECT_FALSE(parse(""));
    EXPECT_FALSE(parse("FACEID/2 STATUS"));              // wrong version
    EXPECT_FALSE(parse("FACEID/1"));                     // no verb
    EXPECT_FALSE(parse("FACEID/1 status"));              // lowercase verb
    EXPECT_FALSE(parse("FACEID/1 AUTH user"));           // no '='
    EXPECT_FALSE(parse("FACEID/1 AUTH user="));          // empty value
    EXPECT_FALSE(parse("FACEID/1 AUTH  user=a"));        // double space
    EXPECT_FALSE(parse("FACEID/1 AUTH user=a user=b"));  // duplicate key
    EXPECT_FALSE(parse("FACEID/1 AUTH User=a"));         // bad key
    EXPECT_FALSE(parse(std::string(FACEID_MAX_LINE + 1, 'x')));
}

TEST(Protocol, FormatRejectsInjection) {
    // A username with a space or newline must never produce a valid line.
    EXPECT_FALSE(faceid::proto::format({FACEID_VERB_AUTH, {{"user", "a b"}}}));
    EXPECT_FALSE(faceid::proto::format({FACEID_VERB_AUTH, {{"user", "a\nFACEID/1 OK"}}}));
    EXPECT_FALSE(faceid::proto::format({FACEID_VERB_AUTH, {{"user", "a=b"}}}));
}

TEST(Protocol, AuthResultNames) {
    for (auto r : {AuthResult::Match, AuthResult::NoMatch, AuthResult::NoFace,
                   AuthResult::SpoofSuspected, AuthResult::Timeout, AuthResult::NotEnrolled,
                   AuthResult::CameraUnavailable, AuthResult::Busy, AuthResult::Error}) {
        EXPECT_EQ(faceid::proto::auth_result_from(faceid::proto::to_string(r)), r);
    }
    EXPECT_EQ(faceid::proto::to_string(AuthResult::SpoofSuspected), "spoof_suspected");
    EXPECT_FALSE(faceid::proto::auth_result_from("yes"));
}
