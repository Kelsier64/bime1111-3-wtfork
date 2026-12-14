#include "Kiosk.h"
#include "Order/OrderCode.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>
#include <random>
#include <chrono>
#include <thread>

namespace {

using ui::Style;

bool isInteger(const std::string& token) {
    const std::size_t start = !token.empty() && (token.front() == '+' || token.front() == '-') ? 1 : 0;
    return start < token.size() && token.find_first_not_of("0123456789", start) == std::string::npos;
}

int integer(const std::string& token, const char* hint) {
    if (isInteger(token)) {
        try {
            return std::stoi(token);
        } catch (const std::out_of_range&) {
            // Treat an out-of-range integer as invalid command input.
        }
    }
    throw std::invalid_argument(hint);
}

int minimumRating(const std::string& token) {
    constexpr auto hint = "Enter a rating from 0 to 5 stars, like rating 4.5.";
    if (isInteger(token)) {
        const int value = integer(token, hint);
        if (value >= 0 && value <= 50) return value <= 5 ? value * 10 : value;
    } else {
        const std::size_t start = !token.empty() && token.front() == '+' ? 1 : 0;
        if (token.find('.') != std::string::npos &&
            token.find_first_not_of("0123456789.", start) == std::string::npos) {
            try {
                std::size_t used = 0;
                const double stars = std::stod(token, &used);
                if (used == token.size() && stars >= 0 && stars <= 5)
                    return static_cast<int>(std::lround(stars * 10));
            } catch (const std::invalid_argument&) {
                // The token did not contain a number.
            } catch (const std::out_of_range&) {
                // The token did not fit a double.
            }
        }
    }
    throw std::invalid_argument(hint);
}

// Commands are case-insensitive; order notes after '#' keep their case, so
// order lines are never lowercased as a whole.
std::string lowercase(std::string text) {
    for (char& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return text;
}

// The command word of a line that holds exactly one word, lowercased; otherwise empty.
std::string singleCommand(const std::string& line) {
    std::istringstream input(line);
    std::string command, extra;
    input >> command;
    return input >> extra ? std::string() : lowercase(command);
}

std::string join(const std::vector<std::string>& parts, const char* separator) {
    std::string result;
    for (const auto& part : parts) result += (result.empty() ? "" : separator) + part;
    return result;
}

bool oneEditApart(std::string_view shorter, std::string_view longer) {
    if (longer.size() - shorter.size() > 1) return false;
    const auto diff = std::mismatch(shorter.begin(), shorter.end(), longer.begin());
    if (diff.first == shorter.end()) return longer.size() != shorter.size();
    const bool sameLength = shorter.size() == longer.size();
    return std::equal(diff.first + (sameLength ? 1 : 0), shorter.end(), diff.second + 1);
}

std::optional<std::string> nearbyCode(const Menu& menu, std::string_view code) {
    if (const auto suggestion = suggestItemCode(menu, code)) return suggestion;
    // The Order module's suggestion hook is a stub in the current build.
    std::optional<std::string> match;
    for (const auto& item : menu.items()) {
        const std::string_view candidate = item.code;
        if (code.size() <= candidate.size() ? !oneEditApart(code, candidate)
                                            : !oneEditApart(candidate, code)) continue;
        if (match) return std::nullopt;
        match = item.code;
    }
    return match;
}

}  // namespace

Kiosk::Kiosk(DeliveryApp& app, MenuLoader loadMenu) : app_(app), loadMenu_(std::move(loadMenu)) {
    app_.setMessage("Welcome! Enter a restaurant ID to see its menu.");
}

bool Kiosk::handle(const std::string& line) {
    std::istringstream input(line);
    std::string command, extra;
    input >> command;
    command = lowercase(command);
    const bool single = !(input >> extra);
    if (single && command == "q") return false;

    if (app_.page() == DeliveryApp::Page::Receipt) {
        if (command.empty()) {
            app_.session().close();
            app_.showPage(DeliveryApp::Page::Restaurants);
            app_.setMessage("Ready for a new order.");
        } else {
            app_.setMessage("Press Enter to return to restaurants.", Style::Warning);
        }
    } else if (app_.page() == DeliveryApp::Page::Help) {
        if (command.empty() || (single && command == "b")) {
            app_.showPage(beforeHelp_);
            app_.setMessage("");
        }
    } else if (app_.page() == DeliveryApp::Page::Qr) {
        if (command.empty() || (single && command == "b")) {
            app_.showPage(DeliveryApp::Page::Menu);
            app_.setMessage("Back to menu. Your cart is saved.");
        } else {
            app_.setMessage("Press Enter or type b to go back to the menu.", Style::Warning);
        }
    } else if (app_.page() == DeliveryApp::Page::Spin) {
        if (single && command == "b") { app_.showPage(DeliveryApp::Page::Restaurants); app_.setMessage("Back to restaurants."); }
        else if (single && command == "pay") {
            if (app_.session().cart().empty()) app_.setMessage("Add an item before checking out.", Style::Error);
            else { app_.checkout(); app_.setMessage("Your order is confirmed.", Style::Success); }
        } else if (single && command == "u") {
            app_.setMessage(app_.session().cart().undo() ? "Undid the last add." : "There is nothing to undo.", Style::Success);
        }
        else if (single && isInteger(command)) {
            try { openRestaurant(integer(command, "Enter a restaurant ID, like 101."), true); }
            catch (const std::exception& e) { app_.setMessage(e.what(), Style::Error); }
        }
        else if (single && command == "start") {
            const auto& choices = app_.spinChoices();
            if (choices.empty()) app_.setMessage("No dishes match the current settings.", Style::Error);
            else { static std::mt19937 rng(std::random_device{}()); std::uniform_int_distribution<int> pick(0, static_cast<int>(choices.size() - 1)); app_.setSpinResult(pick(rng)); app_.setMessage("Type the selected dish code to add it to your cart.", Style::Success); }
        } else if (single && command == "veg") { app_.setSpinVeg(true); refreshSpinChoices(); app_.setMessage("Vegetarian filter enabled. " + std::to_string(app_.spinChoices().size()) + " dishes match.", Style::Success); }
        else if (command == "budget") {
            std::istringstream arguments(line);
            std::string ignored, amount, extra;
            arguments >> ignored >> amount;
            arguments >> extra;
            try { if (amount.empty() || !extra.empty()) throw std::invalid_argument("Enter a price limit, like budget 100."); int value = integer(amount, "Enter a price limit, like budget 100."); if (value < 0) throw std::invalid_argument("Budget must be $0 or more."); app_.setSpinBudget(value); refreshSpinChoices(); app_.setMessage("Price limit set to $" + std::to_string(value) + ". " + std::to_string(app_.spinChoices().size()) + " dishes cost $" + std::to_string(value) + " or less.", Style::Success); }
            catch (const std::exception& e) { app_.setMessage(e.what(), Style::Error); }
        } else if (single && command == "all") { app_.setSpinVeg(false); app_.setSpinBudget(-1); refreshSpinChoices(); app_.setMessage("Filters cleared.", Style::Success); }
        else if (!command.empty()) {
            const auto& choices = app_.spinChoices();
            const OrderParseResult parsed = parseOrderCode(line);
            if (!parsed.requests.empty()) {
                if (app_.spinResult() < 0 || choices.empty()) { app_.setMessage("Type start first to choose a restaurant.", Style::Error); }
                else {
                    const auto& selected = choices[static_cast<std::size_t>(app_.spinResult())];
                    const bool matchesWinner = std::all_of(parsed.requests.begin(), parsed.requests.end(),
                        [&](const OrderRequest& request) { return request.code == selected.item.code; });
                    if (!matchesWinner) {
                        app_.setMessage("The selected dish is " + selected.item.code + " (" + selected.item.name + ").", Style::Error);
                    } else {
                        const Menu menu = loadMenu_(selected.restaurant.id);
                        if (!app_.session().isOpen() || app_.session().restaurant().id != selected.restaurant.id)
                            app_.session().open(selected.restaurant, menu);
                        addOrderLine(line);
                    }
                }
            } else app_.setMessage("Use start, budget 100, veg, or b.", Style::Error);
        }
    } else if (single && (command == "help" || command == "?")) {
        beforeHelp_ = app_.page();
        app_.showPage(DeliveryApp::Page::Help);
        app_.setMessage("");
    } else if (app_.page() == DeliveryApp::Page::HistoryDetail) {
        if (command.empty() || (single && (command == "b" || command == "history"))) {
            app_.showPage(DeliveryApp::Page::History);
            app_.setMessage("");
        } else {
            app_.setMessage("Press Enter or type b to return to history.", Style::Warning);
        }
    } else if (single && command == "history") {
        if (app_.page() == DeliveryApp::Page::Restaurants || app_.page() == DeliveryApp::Page::Menu)
            beforeHistory_ = app_.page();
        openHistory();
    } else if (!command.empty()) {
        if (command == "show" &&
            (app_.page() == DeliveryApp::Page::Restaurants ||
             app_.page() == DeliveryApp::Page::Menu ||
             app_.page() == DeliveryApp::Page::History)) {
            handleShowCommand(lowercase(line));
        } else if (app_.page() == DeliveryApp::Page::Menu) {
            handleMenuCommand(line, command, single);
        } else if (app_.page() == DeliveryApp::Page::History) {
            handleHistoryCommand(lowercase(line));
        } else {
            handleRestaurantCommand(lowercase(line));
        }
    }
    return true;
}

void Kiosk::run(std::istream& in, std::ostream& out, bool clearScreen) {
    while (true) {
        if (clearScreen) out << "\x1B[2J\x1B[H";
        app_.render(out);
        out << std::flush;
        std::string line;
        if (!std::getline(in, line)) {
            out << '\n';
            return;
        }
        if (!clearScreen) out << '\n';
        if (!handle(line)) {
            out << "Bye!\n";
            return;
        }
        if (app_.page() == DeliveryApp::Page::Spin && singleCommand(line) == "start" &&
            !app_.spinChoices().empty())
            animateSpin(out, clearScreen);
    }
}

void Kiosk::refreshSpinChoices() {
    std::vector<DeliveryApp::SpinChoice> choices;
    for (const auto& restaurant : app_.data().getFilteredAndSorted()) {
        const Menu menu = loadMenu_(restaurant.id);
        for (const auto& item : menu.items()) {
            if (item.soldOut || (app_.spinBudget() >= 0 && item.price > app_.spinBudget())) continue;
            bool vegetarian = false;
            for (const auto& tag : item.tags) {
                std::string normalized = tag;
                std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (normalized == "veg") vegetarian = true;
            }
            if (app_.spinVeg() && !vegetarian) continue;
            choices.push_back({restaurant, item});
        }
    }
    app_.setSpinChoices(std::move(choices));
}

void Kiosk::animateSpin(std::ostream& out, bool clearScreen) {
    const auto& choices = app_.spinChoices();
    const int winner = app_.spinResult();
    if (winner < 0 || choices.empty()) return;
    static std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> pick(0, static_cast<int>(choices.size() - 1));
    for (int frame = 0; frame < 18; ++frame) {
        app_.setSpinResult(frame == 17 ? winner : pick(rng));
        // Without clearing, start each frame on a new line after the last prompt.
        if (clearScreen) out << "\x1B[2J\x1B[H";
        else if (frame > 0) out << '\n';
        app_.render(out);
        out << std::flush;
        std::this_thread::sleep_for(std::chrono::milliseconds(70 + frame * 12));
    }
    if (!clearScreen) out << '\n';
    app_.setMessage("Type the highlighted dish code to add it to your cart.", Style::Success);
}

void Kiosk::handleShowCommand(const std::string& line) {
    std::istringstream input(line);
    std::string command, arg, extra;
    input >> command >> arg;
    try {
        if (arg.empty() || (input >> extra))
            throw std::invalid_argument("Enter show 1 to show 8 items per page, like show 8.");
        const int pageSize = integer(arg, "Enter show 1 to show 8 items per page, like show 8.");
        if (pageSize < 1 || pageSize > 8)
            throw std::invalid_argument("Enter a number from 1 to 8, like show 8.");
        app_.setPageSize(pageSize);
        app_.setMessage("Showing " + std::to_string(pageSize) + " items per page.", Style::Success);
    } catch (const std::exception& e) {
        app_.setMessage(e.what(), Style::Error);
    }
}

void Kiosk::handleRestaurantCommand(const std::string& line) {
    RestaurantData& data = app_.data();
    RestaurantList& table = app_.table();
    std::istringstream input(line);
    std::string command, arg, extra;
    input >> command;
    auto end = [&] {
        if (input >> extra) throw std::invalid_argument("Use help to see how to enter this command.");
    };
    try {
        if (command == "spin") {
            end();
            refreshSpinChoices();
            app_.showPage(DeliveryApp::Page::Spin);
            app_.setMessage("Type start to spin.");
        } else if (command == "n" || command == "p") {
            end();
            const auto page = table.getCurrentPage();
            if (command == "n") table.nextPage();
            else table.prevPage();
            app_.setMessage(page != table.getCurrentPage() ? "" :
                command == "n" ? "You're on the last page." : "You're on the first page.");
        } else if (command == "clear") {
            end();
            data.clearFilters();
            table.firstPage();
            app_.setMessage("Filters cleared.", Style::Success);
        } else if (command == "fee") {
            input >> arg;
            end();
            const int fee = integer(arg, "Enter a whole-dollar delivery fee, like fee 30.");
            if (fee < 0) throw std::invalid_argument("Enter a delivery fee of $0 or more.");
            data.setMaxDeliveryFee(fee);
            table.firstPage();
            app_.setMessage("Showing delivery fees up to " + ui::formatPrice(fee) + ".", Style::Success);
        } else if (command == "rating") {
            input >> arg;
            end();
            const int rating = minimumRating(arg);
            data.setMinRating(rating);
            table.firstPage();
            app_.setMessage("Showing ratings of " + ui::formatRating(rating) + " stars and above.",
                            Style::Success);
        } else if (command == "sort") {
            input >> arg;
            end();
            if (arg == "id") data.setSortMode(SortMode::IdAscending);
            else if (arg == "fee") data.setSortMode(SortMode::DeliveryFeeAscending);
            else if (arg == "rating") data.setSortMode(SortMode::RatingDescending);
            else throw std::invalid_argument("Choose sort id, sort fee, or sort rating.");
            table.firstPage();
            app_.setMessage("Sorted by " + std::string(arg == "id" ? "restaurant ID" : arg) + ".",
                            Style::Success);
        } else if (command == "update") {
            constexpr auto hint = "Enter update ID FEE RATING, using a whole-number fee and rating.";
            std::string feeArg, ratingArg;
            input >> arg >> feeArg >> ratingArg;
            end();
            const int id = integer(arg, hint);
            const int fee = integer(feeArg, hint);
            const int rating = integer(ratingArg, hint);
            if (fee < 0 || rating < 0 || rating > 50)
                throw std::invalid_argument("Use a fee of $0 or more and a rating from 0 to 50.");
            if (data.updateRestaurant(id, fee, rating)) {
                table.firstPage();
                app_.setMessage("Updated restaurant " + std::to_string(id) + ".", Style::Success);
            } else {
                app_.setMessage("Restaurant " + std::to_string(id) + " was not found.", Style::Error);
            }
        } else if (command == "open" || isInteger(command)) {
            if (command == "open") input >> arg;
            else arg = command;
            end();
            openRestaurant(integer(arg, "Enter a restaurant ID, like open 107."));
        } else {
            throw std::invalid_argument("Unknown command. Type help to see the available commands.");
        }
    } catch (const std::exception& e) {
        app_.setMessage(e.what(), Style::Error);
    }
}

void Kiosk::openHistory() {
    app_.historyList().firstPage();
    app_.showPage(DeliveryApp::Page::History);
    if (app_.history().empty()) {
        app_.setMessage("No orders have been placed yet.");
    } else {
        app_.setMessage("Enter an order ID (e.g. " + app_.history().newest().code +
                        ") to view its items.");
    }
}

void Kiosk::handleHistoryCommand(const std::string& line) {
    std::istringstream input(line);
    std::string command, arg, extra;
    input >> command;
    const bool single = !(input >> arg);
    if (single && command == "b") {
        app_.showPage(beforeHistory_);
        app_.setMessage(beforeHistory_ == DeliveryApp::Page::Menu ? "Back to menu." : "Back to restaurants.");
        return;
    }
    if (single && (command == "n" || command == "p")) {
        HistoryList& list = app_.historyList();
        const auto page = list.getCurrentPage();
        if (command == "n") list.nextPage();
        else list.prevPage();
        app_.setMessage(page != list.getCurrentPage() ? "" :
            command == "n" ? "You're on the last page." : "You're on the first page.");
        return;
    }

    const std::string target = command == "open" ? arg : command;
    const bool invalidSyntax = command == "open" ? (arg.empty() || static_cast<bool>(input >> extra)) : !single;
    if (invalidSyntax) {
        app_.setMessage("Enter an order ID (like 101A01), n/p for pages, or b to go back.", Style::Error);
        return;
    }

    std::string upper = target;
    for (char& ch : upper) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (app_.openHistoryOrder(upper)) {
        app_.showPage(DeliveryApp::Page::HistoryDetail);
        app_.setMessage("");
    } else {
        app_.setMessage("Order " + upper + " was not found.", Style::Error);
    }
}

void Kiosk::openRestaurant(int id, bool preserveCart) {
    const auto restaurant = app_.data().findById(id);
    if (!restaurant) {
        app_.setMessage("Restaurant " + std::to_string(id) + " was not found.", Style::Error);
        return;
    }
    const Menu menu = loadMenu_(id);
    app_.session().open(*restaurant, menu, !preserveCart);
    menuOpenedFromSpin_ = preserveCart;
    app_.menuList().firstPage();
    app_.showPage(DeliveryApp::Page::Menu);
    if (menu.empty()) {
        app_.setMessage("This restaurant has no menu yet. Type b to go back.", Style::Warning);
    } else {
        app_.setMessage("Choose an item by typing its code.");
    }
}

void Kiosk::handleMenuCommand(const std::string& line, const std::string& command, bool single) {
    OrderSession& session = app_.session();
    if (single && command == "b") {
        if (menuOpenedFromSpin_) {
            menuOpenedFromSpin_ = false;
            app_.showPage(DeliveryApp::Page::Spin);
            app_.setMessage("Back to spin. Your cart is saved.");
        } else {
            const bool hadItems = !session.cart().empty();
            session.close();
            app_.showPage(DeliveryApp::Page::Restaurants);
            app_.setMessage(hadItems ? "Cart cleared. Back to restaurants." : "Back to restaurants.");
        }
    } else if (single && (command == "n" || command == "p")) {
        const bool forward = command == "n";
        app_.setMessage(app_.menuList().turnPage(forward) ? "" :
                        forward ? "You're on the last menu page." : "You're on the first menu page.");
    } else if (single && command == "u") {
        if (session.cart().undo()) app_.setMessage("Undid the last add.", Style::Success);
        else app_.setMessage("There is nothing to undo.", Style::Error);
    } else if (single && command == "pay") {
        if (session.cart().empty()) {
            app_.setMessage("Add an item before checking out.", Style::Error);
        } else {
            app_.checkout();
            app_.setMessage("Your order is confirmed.", Style::Success);
        }
    } else if (single && command == "qr") {
        if (session.menu().empty()) {
            app_.setMessage("There is no menu to show on your phone yet.");
            return;
        }
        try {
            app_.showPhoneMenu();
        } catch (const std::length_error&) {
            app_.setMessage("This menu is too large to show as a QR code on this screen.", Style::Error);
        }
    } else {
        addOrderLine(line);
    }
}

void Kiosk::addOrderLine(const std::string& line) {
    OrderSession& session = app_.session();
    const OrderParseResult parsed = parseOrderCode(line);
    std::vector<std::string> added;
    std::vector<std::string> problems;
    for (const auto& request : parsed.requests) {
        const MenuItem* item = session.menu().find(request.code);
        if (!item) {
            std::string problem = "No item " + request.code + ".";
            if (const auto suggestion = nearbyCode(session.menu(), request.code))
                problem += " Did you mean " + *suggestion + "?";
            problems.push_back(std::move(problem));
            continue;
        }
        try {
            session.cart().add(*item, request.quantity, request.note);
            added.push_back(std::to_string(request.quantity) + ui::kTimes + item->name);
        } catch (const std::invalid_argument& e) {
            problems.push_back(std::string(e.what()) + ".");
        }
    }
    for (const auto& error : parsed.errors)
        problems.push_back(error.message + ": '" + error.token + "'.");

    const std::string additions = added.empty() ? "" : "Added " + join(added, ", ") + ".";
    if (problems.empty() && !added.empty()) {
        app_.setMessage(additions, Style::Success);
    } else if (!problems.empty()) {
        app_.setMessage(added.empty() ? join(problems, " ") : additions + " " + join(problems, " "),
                        added.empty() ? Style::Error : Style::Warning);
    } else {
        app_.setMessage("Type item codes to order, like A1x2 B1.", Style::Error);
    }
}
