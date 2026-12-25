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

/*! \file meanpreservingfuturessmilesection.hpp
    \brief Calibrated mean-preserving price smile for European options on futures
*/

#ifndef quantlib_mean_preserving_futures_smile_section_hpp
#define quantlib_mean_preserving_futures_smile_section_hpp

#include <ql/handle.hpp>
#include <ql/patterns/lazyobject.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/volatility/smilesection.hpp>
#include <optional>
#include <vector>

namespace QuantLib {

    //! Single-expiry smile inferred from opening trades in options on a positive future.
    /*! The current and optional prior base fits are supplied by the caller. The section
        infers a common opening futures level and fits a regularized, nonnegative
        mixture to the supplied calibration quotes. Quote changes trigger a refit of
        these two steps; replace the section when the base parameters or expiry change.

        Calibration premiums are undiscounted. The discount in optionPrice() scales
        the result, and is 1 for the futures-style margin convention in the reference
        study. European calls and puts use the same terminal law. Implied Black
        volatility is defined for strictly positive strikes and time to expiry.

        \see A. Berrada, A mean-preserving smile for pricing Hang Seng futures options
             beyond Black 76, https://zenodo.org/records/24766981 .
    */
    class MeanPreservingFuturesSmileSection : public SmileSection, public LazyObject {
      public:
        struct BaseFit {
            Volatility blackVol, preEventVol, postEventVol; //!< Annualized volatilities.
            Real relativeJump, eventIntensity;              //!< Jump size and annual intensity.
        };
        struct CalibrationQuote {
            Option::Type type;
            Real strike;
            Handle<Quote> price;
        };
        struct FitSettings {
            Real width;            //!< Positive scale for each component's log standard deviation.
            Real inTheMoneyWeight; //!< Within-side weight for an in-the-money quote.
            Real ridge;            //!< Strictly positive quadratic penalty.
            Real fraction;         //!< Fraction of the fitted correction retained, in [0,1].
        };

        //! The paper's settings are {0.30, 0.10, 0.10, 0.80}.
        MeanPreservingFuturesSmileSection(Time exerciseTime,
                                          Handle<Quote> openingFuture,
                                          const BaseFit& current,
                                          std::vector<CalibrationQuote> calibrationQuotes,
                                          const FitSettings& settings,
                                          std::optional<BaseFit> previous = std::nullopt);

        Real minStrike() const override { return 0.0; }
        Real maxStrike() const override { return QL_MAX_REAL; }
        Real atmLevel() const override;
        Real optionPrice(Rate strike,
                         Option::Type type = Option::Call,
                         Real discount = 1.0) const override;
        void update() override { LazyObject::update(); }

      protected:
        Volatility volatilityImpl(Rate strike) const override;
        void performCalculations() const override;

      private:
        struct Distribution;
        const Distribution& fittedDistribution() const;
        Handle<Quote> openingFuture_;
        BaseFit current_, previous_;
        std::vector<CalibrationQuote> quotes_;
        FitSettings settings_;
        mutable ext::shared_ptr<Distribution> distribution_;
    };

}

#endif
