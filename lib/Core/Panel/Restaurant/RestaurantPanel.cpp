#include "Panel/Restaurant/RestaurantPanel.h"
#include "Panel/Component/StatusBar.h"
#include "Panel/Component/Title.h"

#include <memory>
#include <utility>

RestaurantPanel::RestaurantPanel(const RestaurantData& data, int pageSize,
                                 const Feedback& feedback, bool color) {
    addComponent(std::make_unique<Title>("Restaurants", color));
    addComponent(std::make_unique<StatusBar>(data));

    auto table = std::make_unique<RestaurantList>(data, pageSize, color);
    table_ = table.get();
    addComponent(std::move(table));

    addComponent(std::make_unique<CommandBar>(feedback, color,
        std::initializer_list<std::string_view>{
            "ID / open ID  Menu    n / p  Pages    show 8  Page size    history  Orders",
            "fee 30  Max fee    rating 4.5  Min rating    sort fee  Sort    clear  Filters",
            "spin  Food spinner    help  Commands    q  Quit"
        }, "Browse > "));
}
