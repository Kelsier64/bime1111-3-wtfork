#include "DeliveryApp.h"
#include "Kiosk.h"
#include "Menu/Menu.h"

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

namespace {

std::string render(const DeliveryApp& app) {
    std::ostringstream out;
    app.render(out);
    return out.str();
}

class KioskTest : public testing::Test {
protected:
    DeliveryApp app{{{101, "A", 20, 42}, {102, "B", 30, 45}, {103, "C", 10, 48}}, 1};
    std::vector<int> loadedIds;
    Kiosk kiosk{app, [this](int id) {
                    loadedIds.push_back(id);
                    if (id != 101) return Menu{};
                    return Menu({{"A1", "Rice", "Rice", 35, false, {}},
                                 {"A3", "Rice", "Pork Chop", 50, true, {}},
                                 {"B1", "Soup", "Soup", 25, false, {}}});
                }};
};

TEST_F(KioskTest, NavigatesFiltersAndOpensABareIdHiddenByTheFilter) {
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
    EXPECT_EQ(app.table().getCurrentPage(), 1);
    ASSERT_TRUE(kiosk.handle("n"));
    EXPECT_EQ(app.table().getCurrentPage(), 2);
    ASSERT_TRUE(kiosk.handle("p"));
    EXPECT_EQ(app.table().getCurrentPage(), 1);
    ASSERT_TRUE(kiosk.handle("n"));
    ASSERT_TRUE(kiosk.handle("fee 10"));
    EXPECT_EQ(kiosk.message(), "Showing delivery fees up to $10.");
    EXPECT_EQ(app.table().getCurrentPage(), 1);
    EXPECT_EQ(app.table().getTotalPages(), 1);

    ASSERT_TRUE(kiosk.handle("101"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_TRUE(app.session().isOpen());
    EXPECT_EQ(app.session().restaurant().id, 101);
    EXPECT_TRUE(app.session().cart().empty());
    EXPECT_EQ(loadedIds, (std::vector<int>{101}));
}

TEST_F(KioskTest, ShowCommandChangesRestaurantAndMenuPageSizes) {
    ASSERT_TRUE(kiosk.handle("show 2"));
    EXPECT_EQ(app.pageSize(), 2);
    EXPECT_EQ(app.table().getPageSize(), 2);
    EXPECT_EQ(app.table().getCurrentPage(), 1);
    EXPECT_EQ(kiosk.message(), "Showing 2 items per page.");

    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("show 3"));
    EXPECT_EQ(app.menuList().getPageSize(), 3);
    EXPECT_EQ(app.pageSize(), 3);

    for (const auto* bad : {"show 0", "show 9", "show -1", "show 2 extra", "show"}) {
        ASSERT_TRUE(kiosk.handle(bad));
        EXPECT_EQ(app.pageSize(), 3);
    }
}

TEST_F(KioskTest, AcceptsStarRatingsAndLegacyIntegersAndRejectsInvalidInput) {
    ASSERT_TRUE(kiosk.handle("n"));
    ASSERT_TRUE(kiosk.handle("rating 4.5"));
    EXPECT_EQ(app.data().getMinRating(), 45);
    EXPECT_EQ(app.table().getCurrentPage(), 1);
    EXPECT_EQ(app.table().getTotalPages(), 2);
    ASSERT_TRUE(kiosk.handle("rating 4"));
    EXPECT_EQ(app.data().getMinRating(), 40);
    ASSERT_TRUE(kiosk.handle("rating 48"));
    EXPECT_EQ(app.data().getMinRating(), 48);
    for (const auto* badRating : {"rating 5.1", "rating 51", "rating 4.5x", "rating nan"}) {
        ASSERT_TRUE(kiosk.handle(badRating));
        EXPECT_EQ(app.data().getMinRating(), 48);
        EXPECT_EQ(kiosk.message(), "Enter a rating from 0 to 5 stars, like rating 4.5.");
    }
}

TEST_F(KioskTest, HelpListsTheOwnerCommandAndReturnsToTheOriginalScreen) {
    ASSERT_TRUE(kiosk.handle("help"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Help);
    const auto help = render(app);
    EXPECT_NE(help.find("update ID FEE RATING"), std::string::npos);
    EXPECT_NE(help.find("A1x2 B1 #no ice    Add items"), std::string::npos);
    ASSERT_TRUE(kiosk.handle(""));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
    ASSERT_TRUE(kiosk.handle("update 101 25 49"));
    const auto restaurant = app.data().findById(101);
    ASSERT_TRUE(restaurant);
    EXPECT_EQ(restaurant->deliveryFee, 25);
    EXPECT_EQ(restaurant->rating, 49);
    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    ASSERT_TRUE(kiosk.handle("?"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Help);
    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_EQ(app.session().cart().itemCount(), 1);
}

TEST_F(KioskTest, AddsUndoesAndPaysForItemsBeforeReturningToRestaurants) {
    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_EQ(kiosk.message(), "Add an item before checking out.");
    ASSERT_TRUE(kiosk.handle("A1x2 B1 #no cilantro"));
    EXPECT_EQ(kiosk.message(), "Added 2 \xC3\x97 Rice, 1 \xC3\x97 Soup.");
    const auto& cart = app.session().cart();
    ASSERT_EQ(cart.lines().size(), 2u);
    EXPECT_EQ(cart.lines()[1].note, "no cilantro");
    EXPECT_EQ(cart.itemCount(), 3);
    EXPECT_EQ(cart.total(), 95);

    ASSERT_TRUE(kiosk.handle("u"));
    EXPECT_EQ(kiosk.message(), "Undid the last add.");
    ASSERT_EQ(cart.lines().size(), 1u);
    EXPECT_EQ(cart.lines()[0].code, "A1");
    EXPECT_EQ(cart.itemCount(), 2);
    ASSERT_TRUE(kiosk.handle("B1 #no cilantro"));

    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Receipt);
    EXPECT_TRUE(cart.empty());
    const auto receipt = render(app);
    EXPECT_NE(receipt.find("Order #001"), std::string::npos);
    EXPECT_NE(receipt.find("2 \xC3\x97 Rice"), std::string::npos);
    EXPECT_NE(receipt.find("1 \xC3\x97 Soup"), std::string::npos);
    EXPECT_NE(receipt.find("Note: no cilantro"), std::string::npos);
    EXPECT_NE(receipt.find("Total paid"), std::string::npos);
    // Items cost $95; restaurant 101 adds a $20 delivery fee.
    EXPECT_NE(receipt.find("Delivery fee"), std::string::npos);
    EXPECT_NE(receipt.find("$20"), std::string::npos);
    EXPECT_NE(receipt.find("$115", receipt.find("Total paid")), std::string::npos);
    EXPECT_NE(receipt.find("Thank you"), std::string::npos);

    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Receipt);
    ASSERT_TRUE(kiosk.handle("\r"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
    EXPECT_FALSE(app.session().isOpen());
    EXPECT_TRUE(cart.empty());

    ASSERT_TRUE(kiosk.handle("101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_NE(render(app).find("Order #002"), std::string::npos);
    EXPECT_EQ(render(app).find("Note: no cilantro"), std::string::npos);
}

TEST_F(KioskTest, ReportsUnavailableItemsAndClearsCartWhenGoingBack) {
    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    const auto& cart = app.session().cart();

    ASSERT_TRUE(kiosk.handle("A9"));
    EXPECT_EQ(kiosk.message(), "No item A9.");
    EXPECT_EQ(cart.itemCount(), 1);
    ASSERT_TRUE(kiosk.handle("AA1"));
    EXPECT_EQ(kiosk.message(), "No item AA1. Did you mean A1?");
    EXPECT_EQ(cart.itemCount(), 1);
    ASSERT_TRUE(kiosk.handle("A3"));
    EXPECT_EQ(kiosk.message(), "A3 Pork Chop is sold out.");
    ASSERT_EQ(cart.lines().size(), 1u);
    EXPECT_EQ(cart.lines()[0].code, "A1");
    EXPECT_EQ(cart.itemCount(), 1);
    EXPECT_EQ(cart.total(), 35);

    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(kiosk.message(), "Cart cleared. Back to restaurants.");
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
    EXPECT_TRUE(cart.empty());
    EXPECT_FALSE(app.session().isOpen());
}

TEST_F(KioskTest, KeepsTheRestaurantPageWhenTheIdIsMissing) {
    ASSERT_TRUE(kiosk.handle("open 999"));
    EXPECT_EQ(kiosk.message(), "Restaurant 999 was not found.");
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
    EXPECT_FALSE(app.session().isOpen());
    EXPECT_TRUE(app.session().cart().empty());
    EXPECT_TRUE(loadedIds.empty());
}

TEST_F(KioskTest, OpensAnEmptyMenuAndReturnsToRestaurants) {
    ASSERT_TRUE(kiosk.handle("open 102"));
    EXPECT_EQ(kiosk.message(), "This restaurant has no menu yet. Type b to go back.");
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_TRUE(app.session().isOpen());
    EXPECT_TRUE(app.session().menu().empty());
    EXPECT_TRUE(app.session().cart().empty());
    EXPECT_EQ(loadedIds, (std::vector<int>{102}));

    ASSERT_TRUE(kiosk.handle("qr"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_EQ(kiosk.message(), "There is no menu to show on your phone yet.");

    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(kiosk.message(), "Back to restaurants.");
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);
}

TEST_F(KioskTest, PhoneMenuReturnsToTheSameCartAndSupportsQuit) {
    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("A1x2 #no cilantro"));
    const auto& cart = app.session().cart();
    for (const auto* back : {"", "b"}) {
        ASSERT_TRUE(kiosk.handle("qr"));
        ASSERT_EQ(app.page(), DeliveryApp::Page::Qr);
        ASSERT_TRUE(kiosk.handle(back));
        ASSERT_EQ(app.page(), DeliveryApp::Page::Menu);
        ASSERT_EQ(cart.lines().size(), 1u);
        EXPECT_EQ(cart.lines()[0].code, "A1");
        EXPECT_EQ(cart.lines()[0].note, "no cilantro");
        EXPECT_EQ(cart.itemCount(), 2);
    }
    ASSERT_TRUE(kiosk.handle("qr"));
    ASSERT_EQ(app.page(), DeliveryApp::Page::Qr);
    EXPECT_FALSE(kiosk.handle("q"));
}

TEST_F(KioskTest, PhoneMenuExplainsHowToGoBackOnOtherInput) {
    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    ASSERT_TRUE(kiosk.handle("qr"));
    for (const auto* ignored : {"A1", "pay", "help", "hello world"}) {
        SCOPED_TRACE(ignored);
        ASSERT_TRUE(kiosk.handle(ignored));
        EXPECT_EQ(app.page(), DeliveryApp::Page::Qr);
        EXPECT_EQ(kiosk.message(), "Press Enter or type b to go back to the menu.");
        EXPECT_NE(render(app).find("Press Enter or type b to go back to the menu."),
                  std::string::npos);
    }
    EXPECT_EQ(app.session().cart().itemCount(), 1);
    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_EQ(kiosk.message(), "Back to menu. Your cart is saved.");
}

TEST_F(KioskTest, CommandsIgnoreCaseButNotesKeepIt) {
    ASSERT_TRUE(kiosk.handle("SORT FEE"));
    EXPECT_EQ(kiosk.message(), "Sorted by fee.");
    ASSERT_TRUE(kiosk.handle("Open 101"));
    ASSERT_EQ(app.page(), DeliveryApp::Page::Menu);
    ASSERT_TRUE(kiosk.handle("a1x2 #No Cilantro"));
    ASSERT_EQ(app.session().cart().lines().size(), 1u);
    EXPECT_EQ(app.session().cart().lines()[0].note, "No Cilantro");
    ASSERT_TRUE(kiosk.handle("QR"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Qr);
    ASSERT_TRUE(kiosk.handle("B"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    ASSERT_TRUE(kiosk.handle("PAY"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Receipt);
    ASSERT_TRUE(kiosk.handle(""));
    ASSERT_TRUE(kiosk.handle("HISTORY"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    EXPECT_FALSE(kiosk.handle("Q"));
}

TEST(KioskMenuTest, TooLargePhoneMenusKeepTheMenuOpen) {
    // 800 bytes fit a QR code wider than the screen; 3000 exceed the encoder's capacity.
    for (const auto nameLength : {800, 3000}) {
        DeliveryApp app({{101, "Cafe", 0, 45}});
        Kiosk kiosk(app, [nameLength](int) {
            return Menu({{"A1", "Sides", std::string(nameLength, 'A'), 10, false, {}}});
        });
        ASSERT_TRUE(kiosk.handle("open 101"));
        ASSERT_TRUE(kiosk.handle("qr"));
        EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
        EXPECT_EQ(kiosk.message(), "This menu is too large to show as a QR code on this screen.");
    }
}

TEST(KioskMenuTest, PaginatesLongMenusWhileKeepingTheCartVisible) {
    DeliveryApp app({{101, "Cafe", 0, 45}}, 8);
    Kiosk kiosk(app, [](int) {
        std::vector<MenuItem> items;
        for (int i = 1; i <= 15; ++i)
            items.push_back({"A" + std::to_string(i), "Sides", "Dish " + std::to_string(i), 10, false, {}});
        return Menu(items);
    });

    ASSERT_TRUE(kiosk.handle("open 101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    EXPECT_NE(render(app).find("Menu  1 / 2"), std::string::npos);
    EXPECT_EQ(render(app).find("Dish 15"), std::string::npos);
    ASSERT_TRUE(kiosk.handle("n"));
    const auto next = render(app);
    EXPECT_NE(next.find("Menu  2 / 2"), std::string::npos);
    EXPECT_NE(next.find("Dish 15"), std::string::npos);
    EXPECT_NE(next.find("Your cart"), std::string::npos);
    EXPECT_NE(next.find("1 \xC3\x97 Dish 1"), std::string::npos);
    ASSERT_TRUE(kiosk.handle("p"));
    EXPECT_NE(render(app).find("Menu  1 / 2"), std::string::npos);
}

TEST_F(KioskTest, ScriptedRunShowsReceiptAndReturnsToRestaurantsWithoutEscapes) {
    std::istringstream in("open 101\nA1x2\npay\n\nq\n");
    std::ostringstream out;
    kiosk.run(in, out, false);

    const auto transcript = out.str();
    const auto restaurants = transcript.find("FoodPanda  /  Restaurants");
    const auto menu = transcript.find("FoodPanda  /  Menu");
    const auto receipt = transcript.find("FoodPanda  /  Receipt");
    const auto returned = transcript.find("FoodPanda  /  Restaurants", receipt);
    EXPECT_LT(restaurants, menu);
    EXPECT_LT(menu, receipt);
    EXPECT_LT(receipt, returned);
    EXPECT_NE(transcript.find("Added 2 \xC3\x97 Rice.\n"), std::string::npos);
    EXPECT_EQ(transcript.find('\x1B'), std::string::npos);
    EXPECT_NE(transcript.find("Browse > \nBye!\n"), std::string::npos);
    EXPECT_TRUE(app.session().cart().empty());
}

TEST_F(KioskTest, ClearingStillWorksWithColorDisabled) {
    std::istringstream in("q\n");
    std::ostringstream out;
    kiosk.run(in, out);

    const std::string clear = "\x1B[2J\x1B[H";
    const auto transcript = out.str();
    EXPECT_EQ(transcript.compare(0, clear.size(), clear), 0);
    EXPECT_EQ(transcript.find('\x1B', clear.size()), std::string::npos);
}

TEST_F(KioskTest, RecordsHistoryNewestFirstAndOpensOrderDetailsByCode) {
    ASSERT_TRUE(kiosk.handle("history"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    EXPECT_EQ(kiosk.message(), "No orders have been placed yet.");
    EXPECT_NE(render(app).find("No past orders yet."), std::string::npos);
    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);

    // Order 1 at restaurant 101 -> 101A01
    ASSERT_TRUE(kiosk.handle("101"));
    ASSERT_TRUE(kiosk.handle("A1x2 B1 #no cilantro"));
    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_NE(render(app).find("101A01"), std::string::npos);
    ASSERT_TRUE(kiosk.handle(""));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);

    // Order 2 at restaurant 101 again -> 101A02
    ASSERT_TRUE(kiosk.handle("101"));
    ASSERT_TRUE(kiosk.handle("B1"));
    ASSERT_TRUE(kiosk.handle("pay"));
    EXPECT_NE(render(app).find("101A02"), std::string::npos);
    ASSERT_TRUE(kiosk.handle(""));

    // View history: newest (101A02) appears above older (101A01), with 6-char ID on the left.
    ASSERT_TRUE(kiosk.handle("history"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    const auto firstPage = render(app);
    const auto posNewest = firstPage.find("101A02      ");
    const auto posOlder = firstPage.find("101A01      ");
    ASSERT_NE(posNewest, std::string::npos);
    // Page size is 1 in KioskTest, so page 1 has 101A02 and page 2 has 101A01.
    EXPECT_EQ(posOlder, std::string::npos);
    ASSERT_TRUE(kiosk.handle("n"));
    EXPECT_NE(render(app).find("101A01      "), std::string::npos);
    ASSERT_TRUE(kiosk.handle("show 5"));
    const auto allRows = render(app);
    EXPECT_LT(allRows.find("101A02      "), allRows.find("101A01      "));

    // Open invalid code stays on History with error.
    ASSERT_TRUE(kiosk.handle("999Z99"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    EXPECT_EQ(kiosk.message(), "Order 999Z99 was not found.");

    // Open 101A01 (case-insensitive) shows its dishes and note, then returns to History.
    ASSERT_TRUE(kiosk.handle("101a01"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::HistoryDetail);
    const auto detail = render(app);
    EXPECT_NE(detail.find("Order 101A01"), std::string::npos);
    EXPECT_NE(detail.find("2 \xC3\x97 Rice"), std::string::npos);
    EXPECT_NE(detail.find("1 \xC3\x97 Soup"), std::string::npos);
    EXPECT_NE(detail.find("Note: no cilantro"), std::string::npos);
    EXPECT_NE(detail.find("$115", detail.find("Total paid")), std::string::npos);

    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Restaurants);

    // History stays preserved across browsing and opening a menu until q.
    ASSERT_TRUE(kiosk.handle("101"));
    ASSERT_TRUE(kiosk.handle("A1"));
    ASSERT_TRUE(kiosk.handle("history"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::History);
    EXPECT_EQ(app.history().size(), 2u);
    ASSERT_TRUE(kiosk.handle("b"));
    EXPECT_EQ(app.page(), DeliveryApp::Page::Menu);
    EXPECT_EQ(app.session().cart().itemCount(), 1);
    EXPECT_FALSE(kiosk.handle("q"));
}

}  // namespace
