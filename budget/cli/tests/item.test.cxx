#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

import budget.application;
import budget.cli;
import budget.core;

namespace
{
class fake_book_repository final : public budget::application::book_repository
{
  public:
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

    budget::core::book stored_book;
    int load_count{};
    int save_count{};
};

auto run_cli(std::vector<std::string> owned_arguments, fake_book_repository &repository) -> int
{
    std::vector<char *> arguments;
    std::ranges::transform(owned_arguments, std::back_inserter(arguments),
                           [](auto &argument) { return argument.data(); });
    return budget::cli::run(static_cast<int>(arguments.size()), arguments.data(), repository);
}

auto create_month(fake_book_repository &repository, std::string month) -> int
{
    return run_cli({"budget", "month", "new", std::move(month)}, repository);
}

auto create_category(fake_book_repository &repository, std::string name, std::string month) -> int
{
    return run_cli({"budget", "category", "create", std::move(name), "--month", std::move(month)}, repository);
}

auto create_item(fake_book_repository &repository, std::string name, std::string month, std::string expected,
                 std::optional<std::string> category_id = std::nullopt) -> int
{
    auto arguments = std::vector<std::string>{"budget", "item", "create", std::move(name), "--month", std::move(month),
                                              "--expected", std::move(expected)};
    if (category_id)
    {
        arguments.emplace_back("--category");
        arguments.push_back(std::move(*category_id));
    }
    return run_cli(std::move(arguments), repository);
}

auto list_items(fake_book_repository &repository, std::string month,
                std::optional<std::string> category_id = std::nullopt) -> int
{
    auto arguments = std::vector<std::string>{"budget", "item", "list", "--from", month, "--to", std::move(month)};
    if (category_id)
    {
        arguments.emplace_back("--category");
        arguments.push_back(std::move(*category_id));
    }
    return run_cli(std::move(arguments), repository);
}

auto remove_item(fake_book_repository &repository, std::string id, std::string month, bool force = false) -> int
{
    auto arguments = std::vector<std::string>{"budget", "item", "remove", std::move(id), "--month", std::move(month)};
    if (force)
    {
        arguments.emplace_back("--force");
    }
    return run_cli(std::move(arguments), repository);
}
} // namespace

TEST_CASE("item create creates a categorized item with its expected amount")
{
    fake_book_repository repository;
    REQUIRE(create_month(repository, "2026-10") == 0);
    REQUIRE(create_category(repository, "Housing", "2026-10") == 0);
    const auto saves_before_create = repository.save_count;

    CHECK(create_item(repository, "Rent", "2026-10", "1200", "1") == 0);

    const auto items = repository.stored_book.list_items(std::chrono::year{2026} / std::chrono::October);
    REQUIRE(items.has_value());
    REQUIRE(items->size() == 1);
    CHECK(items->front().name == "Rent");
    CHECK(items->front().category_id == 1);
    CHECK(items->front().expected == 1200);
    CHECK(repository.save_count == saves_before_create + 1);
}

TEST_CASE("item create makes an uncategorized item when category is omitted")
{
    fake_book_repository repository;
    REQUIRE(create_month(repository, "2026-10") == 0);

    CHECK(create_item(repository, "Gift", "2026-10", "200") == 0);

    const auto items = repository.stored_book.list_items(std::chrono::year{2026} / std::chrono::October);
    REQUIRE(items.has_value());
    REQUIRE(items->size() == 1);
    CHECK_FALSE(items->front().category_id.has_value());
    CHECK(items->front().expected == 200);
}

TEST_CASE("item create rejects invalid months, missing months, and missing categories")
{
    fake_book_repository repository;

    CHECK(create_item(repository, "Rent", "2026-1", "1200") == 2);
    CHECK(repository.load_count == 0);
    CHECK(repository.save_count == 0);

    CHECK(create_item(repository, "Rent", "2026-10", "1200") == 1);
    CHECK(repository.load_count == 1);
    CHECK(repository.save_count == 0);

    REQUIRE(create_month(repository, "2026-10") == 0);
    const auto saves_before_invalid_category = repository.save_count;
    CHECK(create_item(repository, "Rent", "2026-10", "1200", "99") == 1);
    CHECK(repository.save_count == saves_before_invalid_category);
}

TEST_CASE("item create rejects empty names and duplicate names without saving")
{
    fake_book_repository repository;
    REQUIRE(create_month(repository, "2026-10") == 0);
    REQUIRE(create_item(repository, "Rent", "2026-10", "1200") == 0);
    const auto saves_before_invalid_requests = repository.save_count;

    CHECK(create_item(repository, " \t", "2026-10", "50") == 2);
    CHECK(create_item(repository, "Rent", "2026-10", "1300") == 1);
    CHECK(repository.save_count == saves_before_invalid_requests);
}

TEST_CASE("item list accepts an optional category filter without saving")
{
    fake_book_repository repository;
    REQUIRE(create_month(repository, "2026-10") == 0);
    REQUIRE(create_category(repository, "Housing", "2026-10") == 0);
    REQUIRE(create_item(repository, "Rent", "2026-10", "1200", "1") == 0);
    REQUIRE(create_item(repository, "Gift", "2026-10", "200") == 0);
    const auto loads_before_list = repository.load_count;
    const auto saves_before_list = repository.save_count;

    CHECK(list_items(repository, "2026-10") == 0);
    CHECK(list_items(repository, "2026-10", "1") == 0);
    CHECK(repository.load_count == loads_before_list + 2);
    CHECK(repository.save_count == saves_before_list);
}

TEST_CASE("item list accepts all months and rejects malformed or reversed bounds")
{
    fake_book_repository repository;

    CHECK(run_cli({"budget", "item", "list"}, repository) == 0);
    CHECK(repository.load_count == 1);
    CHECK(run_cli({"budget", "item", "list", "--from", "2026-1"}, repository) == 2);
    CHECK(repository.load_count == 1);
    CHECK(run_cli({"budget", "item", "list", "--from", "2026-11", "--to", "2026-10"}, repository) == 2);
    CHECK(repository.load_count == 1);
    CHECK(repository.save_count == 0);
}

TEST_CASE("item remove deletes an item and reports an unknown item")
{
    fake_book_repository repository;
    REQUIRE(create_month(repository, "2026-10") == 0);
    REQUIRE(create_item(repository, "Rent", "2026-10", "1200") == 0);
    const auto saves_before_remove = repository.save_count;

    CHECK(remove_item(repository, "1", "2026-10") == 0);

    const auto items = repository.stored_book.list_items(std::chrono::year{2026} / std::chrono::October);
    REQUIRE(items.has_value());
    CHECK(items->empty());
    CHECK(repository.save_count == saves_before_remove + 1);

    const auto saves_before_missing_item = repository.save_count;
    CHECK(remove_item(repository, "1", "2026-10") == 1);
    CHECK(repository.save_count == saves_before_missing_item);
}
