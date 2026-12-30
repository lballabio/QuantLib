/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Saanvi Mundra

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

#include <ql/cashflows/iborcoupon.hpp>
#include <ql/cashflows/iborfallbackcouponpricer.hpp>
#include <ql/cashflows/overnightindexedcoupon.hpp>
#include <ql/cashflows/stubiborcoupon.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>
#include <ql/time/calendars/weekendsonly.hpp>
#include <utility>

namespace QuantLib {

    IborFallbackCouponPricer::IborFallbackCouponPricer(
        ext::shared_ptr<OvernightIndex> overnightIndex,
        Spread spreadAdjustment,
        const Date& cessationDate,
        Calendar paymentCalendar,
        Natural publicationLag,
        const Handle<OptionletVolatilityStructure>& v)
    : BlackIborCouponPricer(v), overnightIndex_(std::move(overnightIndex)),
      spreadAdjustment_(spreadAdjustment), cessationDate_(cessationDate),
      paymentCalendar_(std::move(paymentCalendar)), publicationLag_(publicationLag) {
        QL_REQUIRE(overnightIndex_, "no overnight index provided");
        QL_REQUIRE(spreadAdjustment_ != Null<Spread>(), "no spread adjustment provided");
        QL_REQUIRE(cessationDate_ != Date(), "no cessation date provided");
        registerWith(overnightIndex_);
    }

    std::pair<Date, Date>
    IborFallbackCouponPricer::compoundingPeriod(const IborIndex& index,
                                                const Date& fixingDate) const {
        const Calendar calendar = overnightIndex_->fixingCalendar();
        const Date spotDate =
            calendar.advance(fixingDate, static_cast<Integer>(index.fixingDays()), Days);
        const Date start = calendar.advance(spotDate, -2, Days);

        const Period& tenor = index.tenor();
        const bool inMonths = tenor.units() == Months || tenor.units() == Years;
        const Date end =
            calendar.adjust(start + tenor, inMonths ? ModifiedFollowing : Following);
        return {start, end};
    }

    Rate IborFallbackCouponPricer::fallbackRate(const IborIndex& index,
                                                const Date& fixingDate) const {
        const auto [start, end] = compoundingPeriod(index, fixingDate);
        const OvernightIndexedCoupon compounded(end, 1.0, start, end, overnightIndex_);
        // the compounded amount is the same, but the rate is quoted in the Ibor day count
        return compounded.amount() / index.dayCounter().yearFraction(start, end) +
               spreadAdjustment_;
    }

    Date IborFallbackCouponPricer::availableRateFixingDate() const {
        const IborIndex& index = *coupon_->iborIndex();
        const Calendar& calendar =
            paymentCalendar_.empty() ? index.fixingCalendar() : paymentCalendar_;
        const Date observationDate = calendar.advance(coupon_->date(), -2, Days);

        // a rate is published when its last overnight fixing is
        const auto publicationDate = [&](const Date& fixingDate) -> Date {
            const Calendar overnightCalendar = overnightIndex_->fixingCalendar();
            const Date lastFixing =
                overnightCalendar.advance(compoundingPeriod(index, fixingDate).second, -1, Days);
            return overnightCalendar.advance(lastFixing, static_cast<Integer>(publicationLag_),
                                             Days);
        };

        Date fixingDate = fixingDate_;
        // rates are published for all weekdays, including holidays
        while (publicationDate(fixingDate) > observationDate)
            fixingDate = WeekendsOnly().advance(fixingDate, -1, Days);
        return fixingDate;
    }

    void IborFallbackCouponPricer::initialize(const FloatingRateCoupon& coupon) {
        IborCouponPricer::initialize(coupon);

        usesFallback_ = fixingDate_ >= cessationDate_;
        if (!usesFallback_) {
            BlackIborCouponPricer::initialize(coupon);
            return;
        }

        QL_REQUIRE(dynamic_cast<const StubIborCoupon*>(coupon_) == nullptr,
                   "fallback rate not available for coupons on interpolated indexes");

        rateFixingDate_ = availableRateFixingDate();

        const Handle<YieldTermStructure>& curve = overnightIndex_->forwardingTermStructure();
        if (curve.empty())
            discount_ = Null<Real>(); // checked when needed, as in the base class
        else if (coupon_->date() > curve->referenceDate())
            discount_ = curve->discount(coupon_->date());
        else
            discount_ = 1.0;
    }

    Rate IborFallbackCouponPricer::swapletRate() const {
        if (!usesFallback_)
            return BlackIborCouponPricer::swapletRate();
        return gearing_ * fallbackRate(*coupon_->iborIndex(), rateFixingDate_) + spread_;
    }

    void IborFallbackCouponPricer::checkOptionlet() const {
        QL_REQUIRE(!usesFallback_,
                   "caps and floors not supported on coupons using the fallback rate");
    }

    Rate IborFallbackCouponPricer::capletRate(Rate effectiveCap) const {
        checkOptionlet();
        return BlackIborCouponPricer::capletRate(effectiveCap);
    }

    Rate IborFallbackCouponPricer::floorletRate(Rate effectiveFloor) const {
        checkOptionlet();
        return BlackIborCouponPricer::floorletRate(effectiveFloor);
    }

}
