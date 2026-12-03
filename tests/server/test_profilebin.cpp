#include <gst/gst.h>

#include "server/ProfileBin.hpp"
#include "tests/TestSupport.hpp"

int main()
{
   gst_init(nullptr, nullptr);

    ProfileInfo profile;
    profile.name = "hd";
    profile.width = 1280;
    profile.height = 720;
    profile.bitrateKbps = 2500;

    ProfileBin bin(profile);
    CHECK(bin.profile().name == "hd");
    CHECK(bin.profile().state == proto::kStateOff);
    CHECK(bin.setState(proto::kStateReady));
    CHECK(bin.profile().state == proto::kStateReady);
    CHECK(bin.setState(proto::kStateLive));
    CHECK(bin.profile().state == proto::kStateLive);
    CHECK(bin.setState(proto::kStateReady));
    CHECK(bin.profile().state == proto::kStateReady);
    CHECK(bin.setState(proto::kStateOff));
    CHECK(bin.profile().state == proto::kStateOff);
    CHECK(bin.setState(proto::kStateError, "encoder failed"));
    CHECK(bin.profile().state == proto::kStateError);
    CHECK(bin.profile().lastError == "encoder failed");
    CHECK(bin.setState(proto::kStateReady));
    CHECK(bin.profile().state == proto::kStateReady);
    CHECK(bin.profile().lastError.empty());
    CHECK(!bin.setState("unknown"));
    CHECK(bin.profile().state == proto::kStateReady);

    CHECK_EQ(bin.profile().viewers, 0u);
    bin.adjustViewers(+1);
    CHECK_EQ(bin.profile().viewers, 1u);
    bin.adjustViewers(+1);
    CHECK_EQ(bin.profile().viewers, 2u);
    bin.adjustViewers(-1);
    CHECK_EQ(bin.profile().viewers, 1u);
    bin.adjustViewers(-1);
    CHECK_EQ(bin.profile().viewers, 0u);

    // The count may never go negative; the update is refused and the stored
    // value is unchanged.
    CHECK(!bin.adjustViewers(-1));
    CHECK_EQ(bin.profile().viewers, 0u);

    CHECK(bin.createElement() != nullptr);
    CHECK(bin.element() != nullptr);
    CHECK(bin.appSink() != nullptr);
    CHECK(!bin.isDropped());

    bin.setDrop(true);
    CHECK(bin.isDropped());

    bin.setDrop(false);
    CHECK(!bin.isDropped());

    TEST_RETURN();
}
