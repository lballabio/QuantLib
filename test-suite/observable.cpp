/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2015 Klaus Spanderen
 Copyright (C) 2026 Kyrylo Protsenko
 Copyright (C) 2026 Ralf Konrad Eckel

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
#include <ql/indexes/ibor/euribor.hpp>
#include <ql/indexes/inflation/euhicp.hpp>
#include <ql/math/randomnumbers/mt19937uniformrng.hpp>
#include <ql/patterns/observable.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/shared_ptr.hpp>
#include <ql/termstructures/bootstraphelper.hpp>
#include <ql/termstructures/inflation/inflationhelpers.hpp>
#include <ql/termstructures/volatility/capfloor/capfloortermvolsurface.hpp>
#include <ql/termstructures/volatility/optionlet/strippedoptionlet.hpp>
#include <ql/termstructures/volatility/optionlet/strippedoptionletadapter.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/time/daycounters/actualactual.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/calendars/target.hpp>
#include <chrono>
#include <thread>
#include <utility>

#ifdef QL_ENABLE_THREAD_SAFE_OBSERVER_PATTERN
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <boost/date_time/posix_time/posix_time_types.hpp>
#include <list>
#endif

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(ObservableTests)

class RestoreUpdates { // NOLINT(cppcoreguidelines-special-member-functions)
  public:
    ~RestoreUpdates() {
        ObservableSettings::instance().enableUpdates();
    }
};

#ifdef QL_ENABLE_THREAD_SAFE_OBSERVER_PATTERN
class MTUpdateCounter : public Observer {
  public:
    MTUpdateCounter() : counter_(0) {
        ++instanceCounter_;
    }
    ~MTUpdateCounter() {
        --instanceCounter_;
    }
    void update() {
        ++counter_;
    }
    int counter() { return counter_; }
    static int instanceCounter() { return instanceCounter_; }

  private:
    std::atomic<int> counter_;
    static std::atomic<int> instanceCounter_;
};

std::atomic<int> MTUpdateCounter::instanceCounter_(0);

class GarbageCollector {
  public:
    GarbageCollector() : terminate_(false) { }

    void addObj(const ext::shared_ptr<MTUpdateCounter>& updateCounter) {
        std::lock_guard<std::mutex> lock(mutex_);
        objList.push_back(updateCounter);
    }

    void run() {
        while(!terminate_) {
            Size objListSize;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                objListSize = objList.size();
            }

            if (objListSize > 20) {
                // trigger gc
                while (objListSize > 0) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    objList.pop_front();
                    objListSize = objList.size();
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        objList.clear();
    }

    void terminate() {
        terminate_ = true;
    }
  private:
    std::mutex mutex_;
    std::atomic<bool> terminate_;

    std::list<ext::shared_ptr<MTUpdateCounter> > objList;
};
#endif


BOOST_AUTO_TEST_CASE(testObservableSettings) {

    BOOST_TEST_MESSAGE("Testing observable settings...");

    const auto quote = ext::make_shared<SimpleQuote>(100.0);
    UpdateCounter updateCounter;

    updateCounter.registerWith(quote);
    if (updateCounter.counter() != 0) {
        BOOST_FAIL("update counter value is not zero");
    }

   quote->setValue(1.0);
   if (updateCounter.counter() != 1) {
       BOOST_FAIL("update counter value is not one");
   }

   ObservableSettings::instance().disableUpdates(false);
   quote->setValue(2.0);
   if (updateCounter.counter() != 1) {
       BOOST_FAIL("update counter value is not one");
   }
   ObservableSettings::instance().enableUpdates();
   if (updateCounter.counter() != 1) {
       BOOST_FAIL("update counter value is not one");
   }

   ObservableSettings::instance().disableUpdates(true);
   quote->setValue(3.0);
   if (updateCounter.counter() != 1) {
       BOOST_FAIL("update counter value is not one");
   }
   ObservableSettings::instance().enableUpdates();
   if (updateCounter.counter() != 2) {
       BOOST_FAIL("update counter value is not two");
   }

   UpdateCounter updateCounter2;
   updateCounter2.registerWith(quote);
   ObservableSettings::instance().disableUpdates(true);
   for (Size i=0; i < 10; ++i) {
       quote->setValue(Real(i));
   }
   if (updateCounter.counter() != 2) {
       BOOST_FAIL("update counter value is not two");
   }
   ObservableSettings::instance().enableUpdates();
   if (updateCounter.counter() != 3 || updateCounter2.counter() != 1) {
       BOOST_FAIL("update counter values are not correct");
   }
}


BOOST_AUTO_TEST_CASE(testDuplicateRegistration) {
    BOOST_TEST_MESSAGE("Testing duplicate observer registration...");

    const auto observable = ext::make_shared<Observable>();
    UpdateCounter firstObserver;
    UpdateCounter secondObserver;

    const auto firstRegistration = firstObserver.registerWith(observable);
    const auto duplicateRegistration = firstObserver.registerWith(observable);
    secondObserver.registerWith(observable);

    BOOST_CHECK(firstRegistration.second);
    BOOST_CHECK(!duplicateRegistration.second);

    observable->notifyObservers();
    BOOST_CHECK_EQUAL(firstObserver.counter(), 1);
    BOOST_CHECK_EQUAL(secondObserver.counter(), 1);

    BOOST_CHECK_EQUAL(firstObserver.unregisterWith(observable), 1);
    observable->notifyObservers();
    BOOST_CHECK_EQUAL(firstObserver.counter(), 1);
    BOOST_CHECK_EQUAL(secondObserver.counter(), 2);

    BOOST_CHECK(firstObserver.registerWith(observable).second);
    observable->notifyObservers();
    BOOST_CHECK_EQUAL(firstObserver.counter(), 2);
    BOOST_CHECK_EQUAL(secondObserver.counter(), 3);
}


#ifdef QL_ENABLE_THREAD_SAFE_OBSERVER_PATTERN

BOOST_AUTO_TEST_CASE(testAsyncGarbagCollector) {

    BOOST_TEST_MESSAGE("Testing observer pattern with an asynchronous "
                       "garbage collector (JVM/.NET use case)...");

    // This test core dumps if used with the ordinary implementation
    // of the observer pattern (comparable situation
    // in JVM or .NET eco systems).

    const ext::shared_ptr<SimpleQuote> quote(new SimpleQuote(-1.0));

    GarbageCollector gc;
    std::thread workerThread(&GarbageCollector::run, &gc);

    for (Size i=0; i < 10000; ++i) {
        const ext::shared_ptr<MTUpdateCounter> observer(new MTUpdateCounter);
        observer->registerWith(quote);
        gc.addObj(observer);

        for (Size j=0; j < 10; ++j)
            quote->setValue(Real(j));
    }

    gc.terminate();
    workerThread.join();

    if (MTUpdateCounter::instanceCounter() != 0) {
        BOOST_FAIL("garbage collection does not work.");
    }
}

BOOST_AUTO_TEST_CASE(testMultiThreadingGlobalSettings) {
	BOOST_TEST_MESSAGE("Testing observer global settings in a "
		               "multithreading environment...");
	
	const ext::shared_ptr<SimpleQuote> quote(new SimpleQuote(-1.0));

    ObservableSettings::instance().disableUpdates(true);

    GarbageCollector gc;
    std::thread workerThread(&GarbageCollector::run, &gc);

    typedef std::list<ext::shared_ptr<MTUpdateCounter> > local_list_type;
    local_list_type localList;

    for (Size i=0; i < 4000; ++i) {
        const ext::shared_ptr<MTUpdateCounter> observer(new MTUpdateCounter);
        observer->registerWith(quote);

        if ((i%4) == 0) {
            localList.push_back(observer);
            for (Size j=0; j < 5; ++j)
                quote->setValue(Real(j));
        }
        gc.addObj(observer);
    }

    gc.terminate();
    workerThread.join();

    if (localList.size() != Size(MTUpdateCounter::instanceCounter())) {
        BOOST_FAIL("garbage collection does not work.");
    }

    for (local_list_type::iterator iter = localList.begin();
        iter != localList.end(); ++iter) {
        if ((*iter)->counter() != 0) {
            BOOST_FAIL("notification should have been blocked");
        }
    }

    ObservableSettings::instance().enableUpdates();

    for (local_list_type::iterator iter = localList.begin();
        iter != localList.end(); ++iter) {
        if ((*iter)->counter() != 1) {
            BOOST_FAIL("only one notification should have been sent");
        }
    }
}

/* The following tests force the timing of the garbage collector instead of
   waiting for an unlucky moment.  They record what goes wrong instead of
   crashing, since a destructor that ran too early waits until the
   notification is over. */

// Gives up after ten seconds, so that a blocked thread fails the test
// instead of hanging it.
class Event {
  public:
    void set() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            isSet_ = true;
        }
        condition_.notify_all();
    }

    bool wait() {
        std::unique_lock<std::mutex> lock(mutex_);
        return condition_.wait_for(lock, std::chrono::seconds(10), [this] { return isSet_; });
    }

  private:
    std::mutex mutex_;
    std::condition_variable condition_;
    bool isSet_ = false;
};

// Releases objects on its own thread, in the given order; its destructor
// returns when all of them are released.
class Finalizer { // NOLINT(cppcoreguidelines-special-member-functions)
  public:
    Finalizer() : thread_([this] { run(); }) {}

    ~Finalizer() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        condition_.notify_all();
        thread_.join();
    }

    void release(ext::shared_ptr<void> object) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            objects_.push_back(std::move(object));
        }
        condition_.notify_all();
    }

    // sets the event when all objects given so far are released
    void signal(Event& event) {
        release(
            ext::shared_ptr<void>(static_cast<void*>(nullptr), [&event](void*) { event.set(); }));
    }

  private:
    void run() {
        for (;;) {
            std::list<ext::shared_ptr<void>> batch;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                condition_.wait(lock, [this] { return closed_ || !objects_.empty(); });
                if (objects_.empty())
                    return;
                batch.swap(objects_);
            }
            while (!batch.empty())
                batch.pop_front();
        }
    }

    std::mutex mutex_;
    std::condition_variable condition_;
    std::list<ext::shared_ptr<void>> objects_;
    bool closed_ = false;
    std::thread thread_;
};

// What the two threads tell each other; it outlives the observers.
struct GarbageCollection {
    Event destructorEntered, released, notificationOver;
    std::atomic<bool> updating{false}, destroying{false};
    std::atomic<bool> updatedWhileDestroying{false}, destroyedWhileUpdating{false};
    std::atomic<bool> timedOut{false};
};

typedef std::vector<ext::shared_ptr<MTUpdateCounter>> counter_list_type;

counter_list_type registerCounters(const ext::shared_ptr<Observable>& observable) {
    counter_list_type counters;
    for (Size i = 0; i < 10; ++i) {
        counters.push_back(ext::make_shared<MTUpdateCounter>());
        counters.back()->registerWith(observable);
    }
    return counters;
}

void checkCounters(const counter_list_type& counters, int expected) {
    for (const auto& counter : counters)
        BOOST_CHECK_EQUAL(counter->counter(), expected);
}


BOOST_AUTO_TEST_CASE(testNotificationDuringDestruction) {
    BOOST_TEST_MESSAGE("Testing that an observer is not notified while "
                       "the garbage collector destroys it...");

    // half-destroyed but still registered until the notification is over
    // NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
    class SlowlyDestroyedObserver : public Observer {
      public:
        explicit SlowlyDestroyedObserver(GarbageCollection* gc) : gc_(gc) {}
        ~SlowlyDestroyedObserver() override {
            gc_->destroying = true;
            gc_->destructorEntered.set();
            if (!gc_->notificationOver.wait())
                gc_->timedOut = true;
        }
        void update() override {
            if (gc_->destroying)
                gc_->updatedWhileDestroying = true;
        }

      private:
        GarbageCollection* gc_;
    };

    const auto observable = ext::make_shared<Observable>();
    GarbageCollection gc;
    {
        Finalizer finalizer;
        auto observer = ext::make_shared<SlowlyDestroyedObserver>(&gc);
        observer->registerWith(observable);
        finalizer.release(std::move(observer));
        BOOST_CHECK(gc.destructorEntered.wait());

        observable->notifyObservers();
        gc.notificationOver.set();
    }
    BOOST_CHECK(!gc.timedOut);
    BOOST_CHECK(!gc.updatedWhileDestroying);
}


/* A test can't choose where a notification reaches an observer.  The
   observers of a group are therefore all alike, and the one updated when
   half of them have been is the one that acts: some of the others were
   updated already, the rest are still to come. */
const Size groupSize = 20;

struct ObserverGroup {
    std::vector<ext::shared_ptr<Observer>> members;
    Size updates = 0;
    // true once, in the update of the member that acts
    bool reachedActingMember() { return ++updates == groupSize / 2; }
};

template <class T>
void registerGroup(ObserverGroup& group,
                   const ext::shared_ptr<Observable>& observable,
                   GarbageCollection* gc,
                   Finalizer* finalizer) {
    for (Size i = 0; i < groupSize; ++i) {
        group.members.push_back(ext::make_shared<T>(gc, finalizer, &group));
        group.members.back()->registerWith(observable);
    }
}


BOOST_AUTO_TEST_CASE(testLastReferenceReleasedDuringUpdate) {
    BOOST_TEST_MESSAGE("Testing that an observer outlives its update when "
                       "the garbage collector releases it meanwhile...");

    // the acting member owns the others, as a swap owns its coupons
    // NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
    class SelfReleasingObserver : public Observer {
      public:
        SelfReleasingObserver(GarbageCollection* gc, Finalizer* finalizer, ObserverGroup* group)
        : gc_(gc), finalizer_(finalizer), group_(group) {}
        ~SelfReleasingObserver() override {
            gc_->destroying = true;
            if (gc_->updating) {
                gc_->destroyedWhileUpdating = true;
                gc_->released.set();
                if (!gc_->notificationOver.wait())
                    gc_->timedOut = true;
            }
        }
        void update() override {
            if (!group_->reachedActingMember())
                return;

            ext::shared_ptr<Observer> self;
            for (auto& member : group_->members) {
                if (member.get() == this)
                    self = std::move(member);
                else
                    owned_.push_back(std::move(member));
            }
            group_->members.clear();

            gc_->updating = true;
            finalizer_->release(std::move(self));
            finalizer_->signal(gc_->released);
            if (!gc_->released.wait())
                gc_->timedOut = true;
            gc_->updating = false;
        }

      private:
        GarbageCollection* gc_;
        Finalizer* finalizer_;
        ObserverGroup* group_;
        std::vector<ext::shared_ptr<Observer>> owned_;
    };

    const auto observable = ext::make_shared<Observable>();
    GarbageCollection gc;
    ObserverGroup group;
    counter_list_type survivors = registerCounters(observable);
    {
        Finalizer finalizer;
        registerGroup<SelfReleasingObserver>(group, observable, &gc, &finalizer);
        const counter_list_type more = registerCounters(observable);
        survivors.insert(survivors.end(), more.begin(), more.end());

        observable->notifyObservers();
        BOOST_CHECK(gc.destroying);
        gc.notificationOver.set();
    }
    BOOST_CHECK(!gc.timedOut);
    BOOST_CHECK(!gc.destroyedWhileUpdating);
    // the members still to come were destroyed with the acting one
    BOOST_CHECK_EQUAL(group.updates, groupSize / 2);
    checkCounters(survivors, 1);

    observable->notifyObservers();
    BOOST_CHECK_EQUAL(group.updates, groupSize / 2);
    checkCounters(survivors, 2);
}


BOOST_AUTO_TEST_CASE(testDestructionDuringUpdateOfAnotherObserver) {
    BOOST_TEST_MESSAGE("Testing that the garbage collector doesn't wait "
                       "for a notification to end...");

    // the acting member waits in its update until the others are destroyed
    class ReleasingObserver : public Observer {
      public:
        ReleasingObserver(GarbageCollection* gc, Finalizer* finalizer, ObserverGroup* group)
        : gc_(gc), finalizer_(finalizer), group_(group) {}
        void update() override {
            if (!group_->reachedActingMember())
                return;

            for (auto& member : group_->members) {
                if (member.get() != this)
                    finalizer_->release(std::move(member));
            }
            finalizer_->signal(gc_->released);
            if (!gc_->released.wait())
                gc_->timedOut = true;
        }

      private:
        GarbageCollection* gc_;
        Finalizer* finalizer_;
        ObserverGroup* group_;
    };

    const auto observable = ext::make_shared<Observable>();
    GarbageCollection gc;
    ObserverGroup group;
    counter_list_type survivors = registerCounters(observable);
    {
        Finalizer finalizer;
        registerGroup<ReleasingObserver>(group, observable, &gc, &finalizer);
        const counter_list_type more = registerCounters(observable);
        survivors.insert(survivors.end(), more.begin(), more.end());

        observable->notifyObservers();
    }
    BOOST_CHECK(!gc.timedOut);
    // the members still to come were destroyed before they were reached
    BOOST_CHECK_EQUAL(group.updates, groupSize / 2);
    checkCounters(survivors, 1);
}
#endif

BOOST_AUTO_TEST_CASE(testDeepUpdate) {
    BOOST_TEST_MESSAGE("Testing deep update of observers...");

    RestoreUpdates guard;

    Date refDate = Settings::instance().evaluationDate();

    ObservableSettings::instance().disableUpdates(true);

    Handle<YieldTermStructure> yts(
        ext::make_shared<FlatForward>(0, NullCalendar(), 0.02, Actual365Fixed()));
    ext::shared_ptr<IborIndex> ibor = ext::make_shared<Euribor>(3 * Months, yts);
    auto q = ext::make_shared<SimpleQuote>(0.20);
    std::vector<Real> strikes = {0.01, 0.02};
    std::vector<Date> dates = {refDate + 90, refDate + 180};
    std::vector<std::vector<Handle<Quote> > > quotes = {
        {Handle<Quote>(q), Handle<Quote>(q)},
        {Handle<Quote>(q), Handle<Quote>(q)}
    };

    auto vol =
        ext::make_shared<StrippedOptionletAdapter>(ext::make_shared<StrippedOptionlet>(
            0, NullCalendar(), Unadjusted, ibor, dates, strikes, quotes, Actual365Fixed()));

    Real v1 = vol->volatility(refDate + 100, 0.01);
    q->setValue(0.21);
    Real v2 = vol->volatility(refDate + 100, 0.01);
    vol->update();
    Real v3 = vol->volatility(refDate + 100, 0.01);
    vol->deepUpdate();
    Real v4 = vol->volatility(refDate + 100, 0.01);

    QL_CHECK_CLOSE(v1, 0.2, 1E-10);
    QL_CHECK_CLOSE(v2, 0.2, 1E-10);
    QL_CHECK_CLOSE(v3, 0.2, 1E-10);
    QL_CHECK_CLOSE(v4, 0.21, 1E-10);
}


class DummyObserver : public Observer {
  public:
    DummyObserver() = default;
    void update() override {}
};


BOOST_AUTO_TEST_CASE(testEmptyObserverList) {
	BOOST_TEST_MESSAGE("Testing unregisterWith call on empty observer...");

    const auto dummyObserver=ext::make_shared<DummyObserver>();
    dummyObserver->unregisterWith(ext::make_shared<SimpleQuote>(10.0));
}

BOOST_AUTO_TEST_CASE(testAddAndDeleteObserverDuringNotifyObservers) {
    BOOST_TEST_MESSAGE("Testing addition and deletion of observers during notifyObserver...");

    const auto rng
        = ext::make_shared<MersenneTwisterUniformRng>();

    const Size nrInitialObserver = 20;
    const Size nrDeleteDuringUpdate = 5;
    const Size nrAdditionalObserver = 100;
    const Size testRuns = 100;

    class TestSetup {
      public:
        explicit TestSetup(ext::shared_ptr<MersenneTwisterUniformRng> m)
        : rng(std::move(m)), observable(ext::make_shared<Observable>()) {}

        ext::shared_ptr<MersenneTwisterUniformRng> rng;
        ext::shared_ptr<Observable> observable;
        std::vector<ext::shared_ptr<Observer> > expected;
        std::vector<ext::shared_ptr<Observer> > additinalObservers;
    };

    class TestObserver: public Observer {
      public:
        explicit TestObserver(TestSetup* setup = nullptr) : setup_(setup) {}

        void update() override {
            ++updates_;

            if (setup_ != nullptr) {
                for (Size i=0; i < nrAdditionalObserver; ++i) {
                    const ext::shared_ptr<Observer> obs
                        = ext::make_shared<TestObserver>();

                    obs->registerWith(setup_->observable);
                    setup_->additinalObservers.push_back(obs);
                }

                for (Size i=0; i < nrDeleteDuringUpdate; ++i) {
                    const unsigned int j
                        = setup_->rng->nextInt32() % setup_->expected.size();

                    if (setup_->expected[j].get() != this)
                        setup_->expected.erase(setup_->expected.begin()+j);
                }
            }
        }

        Size getUpdates() const { return updates_; }

      private:
        TestSetup* const setup_;
        Size updates_ = 0;
    };

    for (Size t=0; t < testRuns; ++t) {
        const auto setup = ext::make_shared<TestSetup>(rng);

        for (Size i=0; i < nrInitialObserver; ++i) {
            const ext::shared_ptr<Observer> obs = 
                (i == nrInitialObserver/3 || i == nrInitialObserver/2)
                ? ext::make_shared<TestObserver>(setup.get())
                : ext::make_shared<TestObserver>();

            obs->registerWith(setup->observable);
            setup->expected.push_back(obs);
        }

        setup->observable->notifyObservers();

        for (const auto& obs : setup->expected)
            if (ext::dynamic_pointer_cast<TestObserver>(obs)->getUpdates() == 0) {
                BOOST_FAIL("missed observer update detected");
            }
    }
}

class UnregisteringObserver : public Observer {
  public:
    typedef std::vector<ext::shared_ptr<UnregisteringObserver>> list_type;

    // what an update does before it unregisters the other observers
    enum FirstStep { Nothing, RegisterObserver, DestroyObserver };

    UnregisteringObserver(const list_type* all,
                          ext::shared_ptr<Observable> observable,
                          FirstStep firstStep)
    : all_(all), observable_(std::move(observable)), firstStep_(firstStep) {
        registerWith(observable_);
        if (firstStep_ == DestroyObserver)
            addObserver();
    }

    void update() override {
        ++updates_;

        if (firstStep_ == RegisterObserver)
            addObserver();
        else if (firstStep_ == DestroyObserver)
            added_.clear();

        // all others, but never this one: the single-threaded
        // implementation can't remove the observer it is notifying
        for (const auto& observer : *all_) {
            if (observer.get() != this)
                observer->unregisterWith(observable_);
        }
    }

    Size updates() const { return updates_; }

  private:
    void addObserver() {
        added_.push_back(ext::make_shared<DummyObserver>());
        added_.back()->registerWith(observable_);
    }

    const list_type* all_;
    ext::shared_ptr<Observable> observable_;
    FirstStep firstStep_;
    std::vector<ext::shared_ptr<DummyObserver>> added_;
    Size updates_ = 0;
};

void checkUnregisteredObserversAreNotNotified(UnregisteringObserver::FirstStep firstStep) {
    const auto observable = ext::make_shared<Observable>();
    UnregisteringObserver::list_type observers;
    for (Size i = 0; i < 10; ++i) {
        observers.push_back(
            ext::make_shared<UnregisteringObserver>(&observers, observable, firstStep));
    }

    // Whichever observer is notified first unregisters the others, so
    // every notification must reach this one only.
    for (Size notifications = 1; notifications <= 2; ++notifications) {
        observable->notifyObservers();

        Size updates = 0, notified = 0;
        for (const auto& observer : observers) {
            updates += observer->updates();
            notified += observer->updates() > 0 ? 1 : 0;
        }
        BOOST_CHECK_EQUAL(updates, notifications);
        BOOST_CHECK_EQUAL(notified, 1);
    }
}


BOOST_AUTO_TEST_CASE(testUnregisteringDuringNotifyObservers) {
    BOOST_TEST_MESSAGE("Testing that observers unregistered during notifyObservers "
                       "are not notified...");

    checkUnregisteredObserversAreNotNotified(UnregisteringObserver::Nothing);
}


BOOST_AUTO_TEST_CASE(testRegisteringAndUnregisteringDuringNotifyObservers) {
    BOOST_TEST_MESSAGE("Testing that observers unregistered during notifyObservers "
                       "are not notified after a registration...");

    checkUnregisteredObserversAreNotNotified(UnregisteringObserver::RegisterObserver);
}


BOOST_AUTO_TEST_CASE(testDestroyingAndUnregisteringDuringNotifyObservers) {
    BOOST_TEST_MESSAGE("Testing that observers unregistered during notifyObservers "
                       "are not notified after another one is destroyed...");

    checkUnregisteredObserversAreNotNotified(UnregisteringObserver::DestroyObserver);
}


BOOST_AUTO_TEST_CASE(testDestroyingBetweenNotifications) {
    BOOST_TEST_MESSAGE("Testing that the remaining observers are notified "
                       "after others are destroyed...");

    class CountingObserver : public Observer {
      public:
        void update() override { ++updates_; }
        Size updates() const { return updates_; }

      private:
        Size updates_ = 0;
    };

    const auto observable = ext::make_shared<Observable>();
    std::vector<ext::shared_ptr<CountingObserver>> observers;
    const auto addObserver = [&] {
        observers.push_back(ext::make_shared<CountingObserver>());
        observers.back()->registerWith(observable);
    };
    const auto checkNotification = [&] {
        std::vector<Size> expected;
        expected.reserve(observers.size());
        for (const auto& observer : observers)
            expected.push_back(observer->updates() + 1);
        observable->notifyObservers();
        for (Size i = 0; i < observers.size(); ++i)
            BOOST_CHECK_EQUAL(observers[i]->updates(), expected[i]);
    };

    for (Size i = 0; i < 20; ++i)
        addObserver();
    checkNotification();

    // one at a time until none is left, then start again
    while (!observers.empty()) {
        observers.erase(observers.begin() + observers.size() / 2);
        checkNotification();
    }
    addObserver();
    checkNotification();

    // a new observer in place of a destroyed one
    for (Size i = 0; i < 10; ++i) {
        addObserver();
        checkNotification();
        observers.erase(observers.begin());
        addObserver();
        checkNotification();
    }
}


BOOST_AUTO_TEST_CASE(testExceptionDuringNotifyObservers) {
    BOOST_TEST_MESSAGE("Testing that an exception doesn't keep notifyObservers "
                       "from notifying the other observers...");

    class ThrowingObserver : public Observer {
      public:
        void update() override {
            ++updates_;
            QL_FAIL("update failed");
        }
        Size updates() const { return updates_; }

      private:
        Size updates_ = 0;
    };

    const auto observable = ext::make_shared<Observable>();
    std::vector<ext::shared_ptr<ThrowingObserver>> observers;
    for (Size i = 0; i < 3; ++i) {
        observers.push_back(ext::make_shared<ThrowingObserver>());
        observers.back()->registerWith(observable);
    }

    BOOST_CHECK_EXCEPTION(observable->notifyObservers(), Error,
                          ExpectedErrorMessage("could not notify one or more observers"));
    for (const auto& observer : observers)
        BOOST_CHECK_EQUAL(observer->updates(), 1);
}


BOOST_AUTO_TEST_CASE(testDeferredObserverLifetime)
{
    BOOST_TEST_MESSAGE("Testing lifetime of deferred observers...");
    Date today(24, Dec, 2025);
    Settings::instance().evaluationDate() = today;
    Handle<Quote> quote(ext::make_shared<SimpleQuote>(0.02));
    auto zciHelper = ext::make_shared<ZeroCouponInflationSwapHelper>(
        quote, 3 * Months, Date(29, Dec, 2026), TARGET(), ModifiedFollowing,
        ActualActual(ActualActual::ISDA), ext::make_shared<EUHICPXT>(), CPI::Flat);

    ObservableSettings::instance().disableUpdates(true);
    Settings::instance().evaluationDate() = Date(29, Dec, 2025);
    ObservableSettings::instance().enableUpdates();
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
