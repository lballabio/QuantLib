/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2001, 2002, 2003 Sadruddin Rejeb
 Copyright (C) 2004, 2007 StatPro Italia srl
 Copyright (C) 2022 Ralf Konrad Eckel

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

/*! \file discretizedswap.hpp
    \brief Discretized swap class
*/

#ifndef quantlib_discretized_swap_hpp
#define quantlib_discretized_swap_hpp

#include <ql/discretizedasset.hpp>
#include <ql/instruments/vanillaswap.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>

namespace QuantLib {

    namespace detail {

        //! Forwarding basis of a floating leg in a model for the discount curve
        /*! If \f$ P \f$ is the discount curve and \f$ F_i \f$ is the
            forecast rate, without spread, paid by the \f$ i \f$-th
            coupon over the period between \f$ S_i \f$ and
            \f$ T_i \f$, this function returns

            \f[ \beta_i = (1 + F_i \tau_i) \frac{P(0,T_i)}{P(0,S_i)}. \f]

            When the basis is assumed to be deterministic, the value of
            the coupon at time \f$ t \leq S_i \f$ is
            \f$ \beta_i P(t,S_i) - P(t,T_i) \f$ per unit nominal.  This is
            also the assumption made by the finite-difference engines and
            Gaussian1dSwaptionEngine.

            The factors are 1 when the same curve is used for
            forecasting and discounting.  They are also set to 1 if no
            discount curve is passed, if the coupon cannot be forecast
            because the index has no forwarding curve, or if the coupon
            already started.  Forecast errors with a supplied forwarding
            curve are propagated.  Coupons before \c firstCoupon do not
            require a forwarding-basis factor; their factors remain 1.
        */
        std::vector<Real> floatingLegBasis(const FixedVsFloatingSwap::arguments& args,
                                           const Handle<YieldTermStructure>& discountCurve,
                                           Size firstCoupon = 0);

    }

    class DiscretizedSwap : public DiscretizedAsset {
      public:
        /*! The optional \c floatingLegBasis argument contains the
            factors returned by detail::floatingLegBasis; if not
            passed, floating coupons are forecast on the same curve
            used by the lattice.
        */
        DiscretizedSwap(const VanillaSwap::arguments& args,
                        const Date& referenceDate,
                        const DayCounter& dayCounter,
                        std::vector<Real> floatingLegBasis = {});

        DiscretizedSwap(const VanillaSwap::arguments& args,
                        const Date& referenceDate,
                        const DayCounter& dayCounter,
                        std::vector<CouponAdjustment> fixedCouponAdjustments,
                        std::vector<CouponAdjustment> floatingCouponAdjustments,
                        std::vector<Real> floatingLegBasis = {});
        void reset(Size size) override;
        std::vector<Time> mandatoryTimes() const override;

      protected:
        void preAdjustValuesImpl() override;
        void postAdjustValuesImpl() override;

      private:
        VanillaSwap::arguments arguments_;
        std::vector<Time> fixedResetTimes_;
        std::vector<Time> fixedPayTimes_;
        std::vector<CouponAdjustment> fixedCouponAdjustments_;
        std::vector<bool> fixedResetTimeIsInPast_;
        std::vector<Time> floatingResetTimes_;
        std::vector<Time> floatingPayTimes_;
        std::vector<CouponAdjustment> floatingCouponAdjustments_;
        std::vector<bool> floatingResetTimeIsInPast_;
        std::vector<Real> floatingLegBasis_;

        void addFixedCoupon(Size i);
        void addFloatingCoupon(Size i);
    };

}


#endif
