#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

import budget.application;
import budget.core;

#include <chrono>
#include <vector>

namespace
{
struct fake_book_repository final : budget::application::book_repository
{
    budget::core::book stored_book;
    int load_count{};
    int save_count{};

    auto load() -> budget::core::book override
    {
        ++load_count;
        return stored_book;
    }

    void save(const budget::core::book &book) override
    {
        stored_book = book;
        ++save_count;
    }
};

auto local_today() -> budget::core::date
{
    using namespace std::chrono;
    const auto local = current_zone()->to_local(system_clock::now());
    return year_month_day{floor<days>(local)};
}

auto requested_date() -> budget::core::date
{
    using namespace std::chrono;
    return year{2026} / October / 15;
}
} // namespace

TEST_CASE("create_transaction defaults to today's date and expense for an existing item")
{
    fake_book_repository repository;
    const auto date = local_today();
    const auto year_month = std::chrono::year_month{date.year(), date.month()};
    repository.stored_book.create_budget(year_month);
    const auto category_id = repository.stored_book.create_category(year_month, "Groceries");
    REQUIRE(category_id.has_value());
    const auto item_id = repository.stored_book.create_item(year_month, "Milk", *category_id, 100);
    REQUIRE(item_id.has_value());

    const auto response = budget::application::create_transaction(
        repository, {.amount = 5, .item_name = "Milk"});

    REQUIRE(response.has_value());
    CHECK(*response == 1);
    CHECK(repository.load_count == 1);
    CHECK(repository.save_count == 1);
    const auto transactions = repository.stored_book.list_transactions(year_month);
    REQUIRE(transactions.has_value());
    REQUIRE(transactions->size() == 1);
    CHECK(transactions->front().timestamp == date);
    CHECK(transactions->front().type == budget::core::transaction_type::expense);
    CHECK(transactions->front().description == "Milk");
    CHECK(transactions->front().item_id == *item_id);
    CHECK(transactions->front().category_id == *category_id);
}

TEST_CASE("create_transaction accepts an ad hoc description, explicit date, and type")
{
    fake_book_repository repository;
    repository.stored_book.create_budget(std::chrono::year{2026} / std::chrono::October);
    const auto category_id = repository.stored_book.create_category(std::chrono::year{2026} / std::chrono::October,
                                                                    "Gifts");
    REQUIRE(category_id.has_value());

    const auto response = budget::application::create_transaction(
        repository,
        {.date = requested_date(),
         .type = budget::core::transaction_type::income,
         .amount = 500,
         .description = "Money from Sam",
         .category_name = "Gifts"});

    REQUIRE(response.has_value());
    const auto transactions = repository.stored_book.list_transactions(std::chrono::year{2026} / std::chrono::October);
    REQUIRE(transactions.has_value());
    REQUIRE(transactions->size() == 1);
    CHECK(transactions->front().timestamp == requested_date());
    CHECK(transactions->front().type == budget::core::transaction_type::income);
    CHECK(transactions->front().description == "Money from Sam");
    CHECK(transactions->front().category_id == *category_id);
    CHECK_FALSE(transactions->front().item_id.has_value());
}

TEST_CASE("create_transaction reports ambiguous item names and category disambiguates them")
{
    fake_book_repository repository;
    const auto date = requested_date();
    const auto year_month = std::chrono::year_month{date.year(), date.month()};
    repository.stored_book.create_budget(year_month);
    const auto grocery_category = repository.stored_book.create_category(year_month, "Groceries");
    const auto household_category = repository.stored_book.create_category(year_month, "Household");
    REQUIRE(grocery_category.has_value());
    REQUIRE(household_category.has_value());
    REQUIRE(repository.stored_book.create_item(year_month, "Milk", *grocery_category, 100).has_value());
    const auto household_item = repository.stored_book.create_item(year_month, "Milk", *household_category, 100);
    REQUIRE(household_item.has_value());

    const auto ambiguous_response = budget::application::create_transaction(
        repository, {.date = date, .amount = 5, .item_name = "Milk"});
    const auto selected_response = budget::application::create_transaction(
        repository, {.date = date, .amount = 5, .item_name = "Milk", .category_name = "Household"});

    REQUIRE(!ambiguous_response.has_value());
    CHECK(ambiguous_response.error() == budget::application::create_transaction_error::ambiguous_item_name);
    REQUIRE(selected_response.has_value());
    const auto transactions = repository.stored_book.list_transactions(year_month);
    REQUIRE(transactions.has_value());
    REQUIRE(transactions->size() == 1);
    CHECK(transactions->front().item_id == *household_item);
    CHECK(transactions->front().category_id == *household_category);
    CHECK(repository.save_count == 1);
}

TEST_CASE("create_transaction rejects a category that does not own the selected item")
{
    fake_book_repository repository;
    const auto date = requested_date();
    const auto year_month = std::chrono::year_month{date.year(), date.month()};
    repository.stored_book.create_budget(year_month);
    const auto groceries = repository.stored_book.create_category(year_month, "Groceries");
    const auto household = repository.stored_book.create_category(year_month, "Household");
    REQUIRE(groceries.has_value());
    REQUIRE(household.has_value());
    REQUIRE(repository.stored_book.create_item(year_month, "Milk", *groceries, 100).has_value());

    const auto response = budget::application::create_transaction(
        repository,
        {.date = requested_date(), .amount = 5, .item_name = "Milk", .category_name = "Household"});

    REQUIRE(!response.has_value());
    CHECK(response.error() == budget::application::create_transaction_error::category_item_mismatch);
    CHECK(repository.save_count == 0);
}

TEST_CASE("create_transaction rejects missing months, items, categories, and descriptions")
{
    fake_book_repository repository;
    const auto date = requested_date();

    const auto missing_month = budget::application::create_transaction(
        repository, {.date = date, .amount = 5, .description = "Snack"});
    REQUIRE(!missing_month.has_value());
    CHECK(missing_month.error() == budget::application::create_transaction_error::month_not_found);

    const auto year_month = std::chrono::year_month{date.year(), date.month()};
    repository.stored_book.create_budget(year_month);
    const auto missing_item = budget::application::create_transaction(
        repository, {.date = date, .amount = 5, .item_name = "Unknown"});
    const auto missing_category = budget::application::create_transaction(
        repository, {.date = date, .amount = 5, .description = "Snack", .category_name = "Unknown"});
    const auto missing_description = budget::application::create_transaction(
        repository, {.date = date, .amount = 5});

    REQUIRE(!missing_item.has_value());
    CHECK(missing_item.error() == budget::application::create_transaction_error::item_not_found);
    REQUIRE(!missing_category.has_value());
    CHECK(missing_category.error() == budget::application::create_transaction_error::category_not_found);
    REQUIRE(!missing_description.has_value());
    CHECK(missing_description.error() == budget::application::create_transaction_error::invalid_description);
    CHECK(repository.save_count == 0);
}

TEST_CASE("list_transactions returns month-scoped transactions without saving")
{
    fake_book_repository repository;
    const auto date = requested_date();
    const auto year_month = std::chrono::year_month{date.year(), date.month()};
    repository.stored_book.create_budget(year_month);
    REQUIRE(budget::application::create_transaction(
                repository, {.date = date, .amount = 5, .description = "Snack"})
                .has_value());
    const auto loads_before_list = repository.load_count;
    const auto saves_before_list = repository.save_count;

    const auto response = budget::application::list_transactions(
        repository, {.from = year_month, .to = year_month});

    REQUIRE(response.has_value());
    REQUIRE(response->size() == 1);
    CHECK(response->front().year_month == year_month);
    REQUIRE(response->front().transactions.size() == 1);
    CHECK(response->front().transactions.front().description == "Snack");
    CHECK(repository.load_count == loads_before_list + 1);
    CHECK(repository.save_count == saves_before_list);
}

TEST_CASE("list_transactions rejects reversed month bounds without loading the book")
{
    fake_book_repository repository;

    const auto response = budget::application::list_transactions(
        repository,
        {.from = std::chrono::year{2026} / std::chrono::November,
         .to = std::chrono::year{2026} / std::chrono::October});

    REQUIRE(!response.has_value());
    CHECK(response.error() == budget::application::list_transactions_error::from_after_to);
    CHECK(repository.load_count == 0);
    CHECK(repository.save_count == 0);
}
