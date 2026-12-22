/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Eugene Toder

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include "toplevelfixture.hpp"
#include "utilities.hpp"
#include <ql/handle.hpp>
#include <ql/quotes/simplequote.hpp>
#include <string>
#include <type_traits>
#include <utility>

using namespace QuantLib;
using namespace boost::unit_test_framework;

namespace {

    // A name passed as second argument must not be silently converted to bool.
    using Name = const char (&)[5];
    static_assert(!std::is_constructible_v<Handle<Quote>, ext::shared_ptr<Quote>, Name>);
    static_assert(!std::is_constructible_v<RelinkableHandle<Quote>, ext::shared_ptr<Quote>, Name>);

    // Handles to incomplete types can be dereferenced.
    class Incomplete;
    [[maybe_unused]] const ext::shared_ptr<Incomplete>&
    dereference(const Handle<Incomplete>& handle) {
        return *handle;
    }

    void checkEmptyHandle(const Handle<Quote>& handle, bool hasLink) {
        BOOST_CHECK(handle.empty());
        Handle<Quote> copy = handle;  // NOLINT(performance-unnecessary-copy-initialization)
        BOOST_CHECK(copy.empty());
        BOOST_CHECK(handle == copy);
        BOOST_CHECK(!(handle != copy));
        BOOST_CHECK(!(handle < copy));
        BOOST_CHECK(!(copy < handle));

        Handle<Quote> defaultHandle;
        BOOST_CHECK_EQUAL(handle == defaultHandle, !hasLink);
        BOOST_CHECK_EQUAL(handle != defaultHandle, hasLink);
        BOOST_CHECK_EQUAL((handle < defaultHandle) != (defaultHandle < handle), hasLink);
        Handle<Quote> other(nullptr);
        BOOST_CHECK(!(handle == other));
        BOOST_CHECK(handle != other);
        BOOST_CHECK((handle < other) != (other < handle));

        const ExpectedErrorMessage emptyHandleError("empty Handle cannot be dereferenced");
        BOOST_CHECK_EXCEPTION(handle.currentLink(), Error, emptyHandleError);
        BOOST_CHECK_EXCEPTION(handle.operator->(), Error, emptyHandleError);
        BOOST_CHECK_EXCEPTION(*handle, Error, emptyHandleError);
        BOOST_CHECK_EQUAL(bool(ext::shared_ptr<Observable>(handle)), hasLink);
        UpdateCounter observer;
        BOOST_CHECK_EQUAL(observer.registerWith(handle).second, hasLink);
        BOOST_CHECK_EQUAL(observer.unregisterWith(handle), hasLink ? 1 : 0);
    }

}

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(HandleTests)

BOOST_AUTO_TEST_CASE(testEmptyHandles) {
    BOOST_TEST_MESSAGE("Testing empty handle construction and registration...");

    const ext::shared_ptr<Quote> nullQuote;
    checkEmptyHandle(Handle<Quote>(), false);
    checkEmptyHandle(Handle<Quote>(nullQuote), true);
    checkEmptyHandle(Handle<Quote>(nullptr), true);
}

BOOST_AUTO_TEST_CASE(testEmptyRelinkableHandles) {
    BOOST_TEST_MESSAGE("Testing initially empty relinkable handles...");

    const ext::shared_ptr<Quote> nullQuote;
    for (auto handle : {RelinkableHandle<Quote>(), RelinkableHandle<Quote>(nullQuote),
                        RelinkableHandle<Quote>(nullptr)}) {
        checkEmptyHandle(handle, true);
        Handle<Quote> copy = handle;
        auto quote = ext::make_shared<SimpleQuote>(1.0);
        handle.linkTo(quote);
        BOOST_CHECK(handle.currentLink() == quote);
        BOOST_CHECK(copy.currentLink() == quote);
    }
}

BOOST_AUTO_TEST_CASE(testMovedOutHandles) {
    BOOST_TEST_MESSAGE("Testing moved-out handle access and relinking checks...");

    auto quote = ext::make_shared<SimpleQuote>(1.0);
    Handle<Quote> source(quote);
    UpdateCounter observer;
    observer.registerWith(source);
    Handle<Quote> destination(std::move(source));
    checkEmptyHandle(source, false);
    BOOST_CHECK(destination.currentLink() == quote);
    quote->setValue(2.0);
    BOOST_CHECK_EQUAL(observer.counter(), 1);

    RelinkableHandle<Quote> relinkable(quote);
    Handle<Quote> copy = relinkable;
    observer.registerWith(copy);
    RelinkableHandle<Quote> moved(std::move(relinkable));
    checkEmptyHandle(relinkable, false);
    const ext::shared_ptr<Quote> replacement = ext::make_shared<SimpleQuote>(3.0);
    const ExpectedErrorMessage movedOutError("attempting to link a moved-out Handle");
    BOOST_CHECK_EXCEPTION(relinkable.linkTo(replacement), Error, movedOutError);
    BOOST_CHECK_EXCEPTION(relinkable.linkTo(ext::shared_ptr<Quote>(replacement)), Error,
                          movedOutError);
    BOOST_CHECK_EXCEPTION(relinkable.reset(), Error, movedOutError);
    moved.linkTo(replacement);
    BOOST_CHECK(copy.currentLink() == replacement);
    BOOST_CHECK_EQUAL(observer.counter(), 2);
    moved.reset();
    checkEmptyHandle(copy, true);
    BOOST_CHECK_EQUAL(observer.counter(), 3);
}

BOOST_AUTO_TEST_CASE(testEmptyHandleErrorMessage) {
    BOOST_TEST_MESSAGE("Testing type and name in empty-handle errors...");

    auto checkMessage = [](const Handle<Quote>& handle, const std::string& name) {
        auto isExpected = [&](const Error& e) {
            const std::string message = e.what();
            const bool hasName = message.find("name: ") != std::string::npos;
            return message.find("QuantLib::Quote>") != std::string::npos &&
                   (name.empty() ? !hasName : message.find("name: " + name) != std::string::npos);
        };
        BOOST_CHECK_EXCEPTION(handle.currentLink(), Error, isExpected);
        BOOST_CHECK_EXCEPTION(handle.operator->(), Error, isExpected);
        BOOST_CHECK_EXCEPTION(*handle, Error, isExpected);
    };

    checkMessage(Handle<Quote>(), "");
    checkMessage(RelinkableHandle<Quote>(), "");
    checkMessage(Handle<Quote>(nullptr, true, ""), "");
    checkMessage(Handle<Quote>(nullptr, true, "spot"), "spot");

    // The name is shared with copies and is kept when relinking.
    RelinkableHandle<Quote> handle(nullptr, true, "volatility");
    const Handle<Quote> copy = handle;
    checkMessage(copy, "volatility");
    const ext::shared_ptr<Quote> quote = ext::make_shared<SimpleQuote>(1.0);
    handle.linkTo(quote);
    BOOST_CHECK(copy.currentLink() == quote);
    handle.reset();
    checkMessage(handle, "volatility");
    checkMessage(copy, "volatility");
}

BOOST_AUTO_TEST_CASE(testNamedHandleObservability) {
    BOOST_TEST_MESSAGE("Testing notifications from named handles...");

    for (bool registerAsObserver : {false, true}) {
        auto quote = ext::make_shared<SimpleQuote>(1.0);
        RelinkableHandle<Quote> handle(quote, registerAsObserver, "spot");
        UpdateCounter observer;
        observer.registerWith(handle);
        quote->setValue(2.0);
        const Size quoteUpdates = registerAsObserver ? 1 : 0;
        BOOST_CHECK_EQUAL(observer.counter(), quoteUpdates);
        handle.linkTo(ext::make_shared<SimpleQuote>(3.0));
        BOOST_CHECK_EQUAL(observer.counter(), quoteUpdates + 1);
    }
}

BOOST_AUTO_TEST_CASE(testRegisterAsObserver) {
    BOOST_TEST_MESSAGE("Testing handles with and without observation...");

    for (bool registerAsObserver : {false, true}) {
        auto simpleQuote = ext::make_shared<SimpleQuote>(1.0);
        ext::shared_ptr<Quote> quote = simpleQuote;
        RelinkableHandle<Quote> fromLvalue(quote, registerAsObserver);
        RelinkableHandle<Quote> fromRvalue(ext::shared_ptr<Quote>(quote), registerAsObserver);
        UpdateCounter lvalueObserver, rvalueObserver;
        lvalueObserver.registerWith(fromLvalue);
        rvalueObserver.registerWith(fromRvalue);
        simpleQuote->setValue(2.0);
        const Size initialUpdates = registerAsObserver ? 1 : 0;
        BOOST_CHECK_EQUAL(lvalueObserver.counter(), initialUpdates);
        BOOST_CHECK_EQUAL(rvalueObserver.counter(), initialUpdates);

        // Changing observation mode on the same quote must notify handle observers.
        fromLvalue.linkTo(quote, !registerAsObserver);
        fromRvalue.linkTo(ext::shared_ptr<Quote>(quote), !registerAsObserver);
        BOOST_CHECK_EQUAL(lvalueObserver.counter(), initialUpdates + 1);
        BOOST_CHECK_EQUAL(rvalueObserver.counter(), initialUpdates + 1);

        simpleQuote->setValue(3.0);
        BOOST_CHECK_EQUAL(lvalueObserver.counter(), 2);
        BOOST_CHECK_EQUAL(rvalueObserver.counter(), 2);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
