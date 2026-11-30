/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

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

/*! \file twofactorhestonsmileengine.hpp
    \brief European two-factor Heston pricing with an optional normalized call grid
*/

#ifndef quantlib_two_factor_heston_smile_engine_hpp
#define quantlib_two_factor_heston_smile_engine_hpp

#include <ql/handle.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/math/matrix.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>
#include <optional>
#include <vector>

namespace QuantLib {

    //! Calibrated European smile with independent slow and fast CIR variance factors.
    /*! The factors can run on separate clocks. The fast factor can drive a
        compensated Cox process with negative exponential marks. An independent
        compensated, negatively skewed tempered-stable component runs on calendar time.
        A convex combination with a normalized call grid specifies European marginals.
        All times are in years from the calibration reference date.
    */
    class TwoFactorHestonSmile {
      public:
        struct Factor {
            Real v0, theta, kappa, sigma, rho;
        };
        struct Jumps {
            Real temperedScale = 0.0, activity = 1.5, tempering = 18.0;
            Real coxIntensity = 0.0, markRate = 20.0;
        };
        //! Constant rates from the preceding end time (initially zero); unit rates thereafter.
        struct ClockInterval {
            Time end;
            Real slowRate, fastRate;
        };
        //! Dimensionless call prices C/(discount * forward) at strikes K/forward.
        /*! Rows index strictly increasing maturities, columns index strikes from
            zero to a finite right endpoint. The endpoint calls must be one and zero.
            Interpolation is linear in strike and time, starting from intrinsic
            value at time zero and retaining the last slice beyond the last maturity.
        */
        struct MarginalGrid {
            std::vector<Time> times;
            std::vector<Real> strikes;
            Matrix calls;
            Real affineWeight;
        };

        TwoFactorHestonSmile(Factor slow, Factor fast, Jumps jumps,
                             std::vector<ClockInterval> clocks = {},
                             std::optional<MarginalGrid> grid = std::nullopt,
                             Size integrationOrder = 32);

        //! Present value; eventVariance is the cumulative Gaussian log-return variance.
        Real price(Option::Type type, Real forward, Real strike, Time maturity,
                   DiscountFactor discount = 1.0, Real eventVariance = 0.0) const;

      private:
        Real affinePrice(Option::Type, Real forward, Real strike, Time,
                         DiscountFactor, Real eventVariance) const;
        Factor slow_, fast_;
        Jumps jumps_;
        std::vector<ClockInterval> clocks_;
        std::optional<MarginalGrid> grid_;
        GaussLegendreIntegration integration_;
    };

    //! VanillaOption engine for European plain-vanilla calls and puts.
    class TwoFactorHestonSmileEngine : public VanillaOption::engine {
      public:
        //! Uniform variance over the preceding window plus a jump on the event date.
        struct VarianceEvent {
            Date date;
            Natural windowDays;
            Real variance, jumpShare;
        };

        /*! The two curves share the as-of date; the rate curve supplies the time metric.
            Calibrated clock and grid tenors are relative to this as-of date.
            Scheduled events use absolute dates and calendar-day windows.
        */
        TwoFactorHestonSmileEngine(Handle<Quote> spot, Handle<YieldTermStructure> riskFree,
                                   Handle<YieldTermStructure> dividends,
                                   TwoFactorHestonSmile smile,
                                   std::vector<VarianceEvent> events = {});
        void calculate() const override;

      private:
        Handle<Quote> spot_;
        Handle<YieldTermStructure> riskFree_, dividends_;
        TwoFactorHestonSmile smile_;
        std::vector<VarianceEvent> events_;
    };

}

#endif
