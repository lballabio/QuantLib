/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
Copyright (C) 2013 Chris Higgs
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


#include <ql/patterns/observable.hpp>

#ifndef QL_ENABLE_THREAD_SAFE_OBSERVER_PATTERN

namespace QuantLib {

    void ObservableSettings::enableUpdates() {
        updatesEnabled_  = true;
        updatesDeferred_ = false;

        // if there are outstanding deferred updates, do the notification
        if (!deferredObservers_.empty()) {
            bool successful = true;
            std::string errMsg;
            runningDeferredUpdates_ = true;

            for (const auto& [deferredObserver, isValid] : deferredObservers_) {
                if (!isValid)
                    continue;

                try {
                    deferredObserver->update();
                } catch (std::exception& e) {
                    successful = false;
                    errMsg = e.what();
                } catch (...) {
                    successful = false;
                }
            }

            deferredObservers_.clear();
            runningDeferredUpdates_ = false;

            QL_ENSURE(successful,
                  "could not notify one or more observers: " << errMsg);
        }

    }


    void Observable::notifyObservers() {
        if (!ObservableSettings::instance().updatesEnabled()) {
            // if updates are only deferred, flag this for later notification
            // these are held centrally by the settings singleton
            ObservableSettings::instance().registerDeferredObservers(observers_);
        } else if (!observers_.empty()) {
            bool successful = true;
            std::string errMsg;
            for (auto* observer : observers_) {
                try {
                    observer->update();
                } catch (std::exception& e) {
                    // quite a dilemma. If we don't catch the exception,
                    // other observers will not receive the notification
                    // and might be left in an incorrect state. If we do
                    // catch it and continue the loop (as we do here) we
                    // lose the exception. The least evil might be to try
                    // and notify all observers, while raising an
                    // exception if something bad happened.
                    successful = false;
                    errMsg = e.what();
                } catch (...) {
                    successful = false;
                }
            }
            QL_ENSURE(successful,
                  "could not notify one or more observers: " << errMsg);
        }
    }

}

#else

namespace QuantLib {

    void Observable::registerObserver(const ext::shared_ptr<Observer::Proxy>& observerProxy) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        // an observer registered twice is notified once, as in the
        // single-threaded implementation
        if (observers_.insert(observerProxy).second)
            dropSnapshot();
    }

    void Observable::unregisterObserver(const ext::shared_ptr<Observer::Proxy>& observerProxy,
                                        bool destroyed) {
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            if (observers_.erase(observerProxy) != 0) {
                if (!destroyed)
                    dropSnapshot();
                else if (snapshot_)
                    ++snapshot_->destroyed;
            }
        }

        if (ObservableSettings::instance().updatesDeferred()) {
            std::lock_guard<std::mutex> sLock(ObservableSettings::instance().mutex_);
            if (ObservableSettings::instance().updatesDeferred())
                ObservableSettings::instance().unregisterDeferredObserver(observerProxy);
        }
    }

    void Observable::notifyObservers() {
        if (ObservableSettings::instance().updatesEnabled()) {
            updateObservers();
        }
        else {
            bool updatesEnabled = false;
            {
                std::lock_guard<std::mutex> sLock(ObservableSettings::instance().mutex_);
                updatesEnabled = ObservableSettings::instance().updatesEnabled();

                if (ObservableSettings::instance().updatesDeferred()) {
                    std::lock_guard<std::recursive_mutex> lock(mutex_);
                    ObservableSettings::instance().registerDeferredObservers(observers_);
                }
            }

            if (updatesEnabled)
                updateObservers();
        }
    }

    bool Observable::isRegistered(const ext::shared_ptr<Observer::Proxy>& observerProxy) const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return observers_.find(observerProxy) != observers_.end();
    }

    void Observable::dropSnapshot() {
        if (snapshot_) {
            snapshot_->outdated = true;
            snapshot_.reset();
        }
    }

    void Observable::updateObservers() {
        ext::shared_ptr<const Snapshot> snapshot;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            // rebuild it once more than a quarter of its observers are destroyed
            if (snapshot_ && 4 * snapshot_->destroyed > snapshot_->proxies.size())
                dropSnapshot();
            if (observers_.empty())
                return;
            if (!snapshot_)
                snapshot_ = ext::make_shared<Snapshot>(observers_);
            snapshot = snapshot_;
        }

        bool successful = true;
        std::string errMsg;
        for (const auto& proxy : snapshot->proxies) {
            // skip observers that have unregistered in the meantime
            if (snapshot->outdated && !isRegistered(proxy))
                continue;

            try {
                proxy->update();
            } catch (std::exception& e) {
                // as in the single-threaded implementation, notify all
                // observers before raising an exception
                successful = false;
                errMsg = e.what();
            } catch (...) {
                successful = false;
            }
        }
        QL_ENSURE(successful, "could not notify one or more observers: " << errMsg);
    }

}

#endif
