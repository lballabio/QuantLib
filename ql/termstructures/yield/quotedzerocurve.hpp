/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 SoftSolutions! srl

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

/*! \file quotedzerocurve.hpp
    \brief interpolated zero curve driven by quoted zero rates
*/

#ifndef quantlib_quoted_zero_curve_hpp
#define quantlib_quoted_zero_curve_hpp

#include <ql/interestrate.hpp>
#include <ql/patterns/lazyobject.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/yield/bootstraptraits.hpp>
#include <algorithm>
#include <type_traits>
#include <utility>
#include <vector>

namespace QuantLib {

    //! Interpolated zero curve whose pillar rates are given by quotes
    /*! Each pillar reproduces exactly the zero rate quoted for its date,
        expressed with the curve day counter and the given compounding and
        frequency.  The curve is recalculated lazily when any quote changes.

        As in PiecewiseYieldCurve, pillars are sorted, pillars on or before
        the reference date are ignored, and the node at the reference date
        takes the value of the first pillar.

        Traits can be ZeroYield (interpolation of continuous zero rates)
        or SimpleZeroYield (interpolation of simple zero rates).

        \ingroup yieldtermstructures
    */
    template <class Traits, class Interpolator>
    class QuotedZeroCurve : public Traits::template curve<Interpolator>::type,
                            public LazyObject {
        static_assert(std::is_same_v<Traits, ZeroYield> ||
                          std::is_same_v<Traits, SimpleZeroYield>,
                      "QuotedZeroCurve supports ZeroYield and SimpleZeroYield only");
        typedef typename Traits::template curve<Interpolator>::type base_curve;

      public:
        QuotedZeroCurve(const Date& referenceDate,
                        const std::vector<Date>& pillarDates,
                        const std::vector<Handle<Quote> >& zeroRates,
                        const DayCounter& dayCounter,
                        Compounding compounding = Continuous,
                        Frequency frequency = Annual,
                        const Interpolator& interpolator = {});

        //! \name inspectors
        //@{
        const std::vector<Real>& data() const override {
            calculate();
            return base_curve::data();
        }
        //@}
        //! \name Observer interface
        //@{
        void update() override { LazyObject::update(); }
        //@}

      private:
        void performCalculations() const override;
        DiscountFactor discountImpl(Time t) const override {
            calculate();
            return base_curve::discountImpl(t);
        }

        std::vector<Handle<Quote> > quotes_;
        Compounding compounding_;
        Frequency frequency_;
    };


    template <class T, class I>
    QuotedZeroCurve<T, I>::QuotedZeroCurve(const Date& referenceDate,
                                           const std::vector<Date>& pillarDates,
                                           const std::vector<Handle<Quote> >& zeroRates,
                                           const DayCounter& dayCounter,
                                           Compounding compounding,
                                           Frequency frequency,
                                           const I& interpolator)
    : base_curve(referenceDate, dayCounter, {}, {}, interpolator),
      compounding_(compounding), frequency_(frequency) {
        QL_REQUIRE(pillarDates.size() == zeroRates.size(),
                   "pillar dates/quotes count mismatch");

        // sorted pillars after the reference date
        std::vector<std::pair<Date, Handle<Quote> > > pillars;
        for (Size i = 0; i < pillarDates.size(); ++i)
            if (pillarDates[i] > referenceDate)
                pillars.emplace_back(pillarDates[i], zeroRates[i]);
        QL_REQUIRE(!pillars.empty(), "no pillar after the reference date " << referenceDate);
        std::stable_sort(pillars.begin(), pillars.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });

        this->dates_.assign(1, referenceDate);
        for (const auto& p : pillars) {
            this->dates_.push_back(p.first);
            quotes_.push_back(p.second);
            registerWith(p.second);
        }
        // also rejects duplicated pillars
        this->setupTimes(this->dates_, referenceDate, dayCounter);
        this->data_.assign(this->dates_.size(), 0.0);
        this->setupInterpolation();
    }

    template <class T, class I>
    void QuotedZeroCurve<T, I>::performCalculations() const {
        constexpr Compounding nodeCompounding =
            std::is_same_v<T, ZeroYield> ? Continuous : Simple;
        for (Size i = 1; i < this->dates_.size(); ++i) {
            QL_REQUIRE(quotes_[i - 1]->isValid(),
                       "invalid quote for pillar " << this->dates_[i]);
            InterestRate r(quotes_[i - 1]->value(), this->dayCounter(), compounding_, frequency_);
            this->data_[i] = r.equivalentRate(nodeCompounding, Annual, this->times_[i]).rate();
        }
        // flat before the first pillar, as in the bootstrap
        this->data_[0] = this->data_[1];
        this->interpolation_.update();
    }

}

#endif
