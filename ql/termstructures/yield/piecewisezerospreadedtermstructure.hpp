/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2006 Roland Lichters
 Copyright (C) 2006, 2008, 2014 StatPro Italia srl
 Copyright (C) 2010 Robert Philipp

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

/*! \file piecewisezerospreadedtermstructure.hpp
    \brief Piecewise-zero-spreaded term structure
*/

#ifndef quantlib_piecewise_zero_spreaded_term_structure_hpp
#define quantlib_piecewise_zero_spreaded_term_structure_hpp

#include <ql/math/interpolations/linearinterpolation.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/yield/derivedtermstructure.hpp>
#include <ql/termstructures/yield/zeroyieldstructure.hpp>
#include <utility>
#include <vector>

namespace QuantLib {

  //! Yield curve with an added vector of spreads on the zero-yield rate
  /*! The zero-yield spread at any given date is interpolated
      between the input data.

      \note This term structure will remain linked to the original
            structure, i.e., any changes in the latter will be
            reflected in this structure as well.

      \ingroup yieldtermstructures
  */

  template <class Interpolator>
  class InterpolatedPiecewiseZeroSpreadedTermStructure
        : public RelativeDerivedYieldTermStructure<ZeroYieldStructure> {
    public:
      InterpolatedPiecewiseZeroSpreadedTermStructure(Handle<YieldTermStructure>,
                                                     std::vector<Handle<Quote>> spreads,
                                                     std::vector<Date> dates,
                                                     Compounding comp = Continuous,
                                                     Frequency freq = NoFrequency,
                                                     Interpolator factory = Interpolator());

      /*! \deprecated Use the constructor without a day counter.
                      Deprecated in version 1.41.
      */
      [[deprecated("Use the constructor without DayCounter")]]
      InterpolatedPiecewiseZeroSpreadedTermStructure(Handle<YieldTermStructure>,
                                                     std::vector<Handle<Quote>> spreads,
                                                     std::vector<Date> dates,
                                                     Compounding comp,
                                                     Frequency freq,
                                                     const DayCounter& dc,
                                                     Interpolator factory = Interpolator());
      //! \name YieldTermStructure interface
      //@{
      Date maxDate() const override;

      //! Discount-factor derivatives with respect to the input zero spreads.
      /*! Entry i is the derivative per unit change in spread i, with the base
          curve and other spreads held fixed. Multiply by 1e-4 for a first-order
          change per basis point. The result follows the input date order.
          Inside the spread grid the interpolator must provide node sensitivities.
      */
      std::vector<Real> discountSpreadSensitivities(Time t, bool extrapolate = false) const;
      std::vector<Real> discountSpreadSensitivities(const Date& d, bool extrapolate = false) const {
          return discountSpreadSensitivities(timeFromReference(d), extrapolate);
      }
      //@}
    protected:
      //! returns the spreaded zero yield rate
      Rate zeroYieldImpl(Time) const override;
      void update() override;

    private:
      void updateInterpolation();
      InterestRate spreadedRate(Time t) const;
      Real calcSpread(Time t) const;
      std::vector<Handle<Quote> > spreads_;
      std::vector<Date> dates_;
      std::vector<Time> times_;
      std::vector<Spread> spreadValues_;
      Compounding comp_;
      Frequency freq_;
      Interpolator factory_;
      Interpolation interpolator_;
  };

    //! Piecewise zero-spreaded yield curve based on linear interpolation of zero rates
    /*! \ingroup yieldtermstructures */

    typedef InterpolatedPiecewiseZeroSpreadedTermStructure<Linear> PiecewiseZeroSpreadedTermStructure;


    // inline definitions

    #ifndef __DOXYGEN__

    template <class T>
    inline InterpolatedPiecewiseZeroSpreadedTermStructure<
        T>::InterpolatedPiecewiseZeroSpreadedTermStructure(Handle<YieldTermStructure> h,
                                                           std::vector<Handle<Quote>> spreads,
                                                           std::vector<Date> dates,
                                                           Compounding comp,
                                                           Frequency freq,
                                                           T factory)
    : RelativeDerivedYieldTermStructure(std::move(h)), spreads_(std::move(spreads)),
      dates_(std::move(dates)), times_(dates_.size()), spreadValues_(dates_.size()),
      comp_(comp), freq_(freq), factory_(std::move(factory)) {
        QL_REQUIRE(!spreads_.empty(), "no spreads given");
        QL_REQUIRE(spreads_.size() == dates_.size(),
                   "spread and date vector have different sizes");
        for (auto& spread : spreads_)
            registerWith(spread);
        interpolator_ = detail::interpolateWithoutUpdate(
            factory_, times_.begin(), times_.end(), spreadValues_.begin());
        if (!originalCurve_.empty())
            updateInterpolation();
    }

    template <class T>
    inline InterpolatedPiecewiseZeroSpreadedTermStructure<
        T>::InterpolatedPiecewiseZeroSpreadedTermStructure(Handle<YieldTermStructure> h,
                                                           std::vector<Handle<Quote>> spreads,
                                                           std::vector<Date> dates,
                                                           Compounding comp,
                                                           Frequency freq,
                                                           const DayCounter& dc,
                                                           T factory)
    : InterpolatedPiecewiseZeroSpreadedTermStructure(
        std::move(h), std::move(spreads), std::move(dates), comp, freq, std::move(factory)
    ) {}

    #endif

    template <class T>
    inline Date InterpolatedPiecewiseZeroSpreadedTermStructure<T>::maxDate() const {
        return std::min(originalCurve_->maxDate(), dates_.back());
    }

    template <class T>
    inline std::vector<Real>
    InterpolatedPiecewiseZeroSpreadedTermStructure<T>::discountSpreadSensitivities(
        Time t, bool extrapolate) const {
        checkRange(t, extrapolate);
        std::vector<Real> result(spreads_.size(), 0.0);
        if (t == 0.0)
            return result;

        const Real derivative = spreadedRate(t).discountFactorFirstDerivative(t);
        // Match calcSpread's flat extensions, independently of the interpolator.
        if (t <= times_.front()) {
            result.front() = derivative;
        } else if (t >= times_.back()) {
            result.back() = derivative;
        } else {
            const auto weights = interpolator_.nodeSensitivities(t, true);
            QL_REQUIRE(!weights.empty(), "spread interpolator does not provide node sensitivities");
            for (const auto& [i, weight] : weights)
                result[i] += derivative * weight;
        }
        return result;
    }

    template <class T>
    inline InterestRate
    InterpolatedPiecewiseZeroSpreadedTermStructure<T>::spreadedRate(Time t) const {
        const Rate base = originalCurve_->zeroRate(t, comp_, freq_, true);
        return InterestRate(base + calcSpread(t), dayCounter(), comp_, freq_);
    }

    template <class T>
    inline Rate
    InterpolatedPiecewiseZeroSpreadedTermStructure<T>::zeroYieldImpl(Time t) const {
        return spreadedRate(t).equivalentRate(Continuous, NoFrequency, t);
    }

    template <class T>
    inline Spread
    InterpolatedPiecewiseZeroSpreadedTermStructure<T>::calcSpread(Time t) const {
        if (t <= times_.front()) {
            return spreadValues_.front();
        } else if (t >= times_.back()) {
            return spreadValues_.back();
        } else {
            return interpolator_(t, true);
        }
    }

    template <class T>
    inline void InterpolatedPiecewiseZeroSpreadedTermStructure<T>::update() {
        if (!originalCurve_.empty())
            updateInterpolation();
        RelativeDerivedYieldTermStructure::update();
    }

    template <class T>
    inline void InterpolatedPiecewiseZeroSpreadedTermStructure<T>::updateInterpolation() {
        for (Size i = 0; i < dates_.size(); i++) {
            times_[i] = timeFromReference(dates_[i]);
            spreadValues_[i] = spreads_[i]->value();
        }
        interpolator_.update();
    }

}


#endif
