/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Shreehitha Arushan Cheekoti 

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

/*! \file ssviblackvolsurface.hpp
    \brief SSVI (surface SVI) Black volatility surface
*/

#ifndef quantlib_ssvi_black_vol_surface_hpp
#define quantlib_ssvi_black_vol_surface_hpp

#include <ql/handle.hpp>
#include <ql/quote.hpp>
#include <ql/termstructures/volatility/equityfx/blackvoltermstructure.hpp>
#include <ql/termstructures/yieldtermstructure.hpp>
#include <vector>

namespace QuantLib {

    //! Curvature function \f$ \varphi(\theta) \f$ of an SSVI surface
    /*! Derived classes must return a strictly positive value for
        \f$ \theta > 0 \f$ and must check, given the correlation
        \f$ \rho \f$, that the resulting surface is free of static
        arbitrage.
    */
    class SsviPhi {
      public:
        virtual ~SsviPhi() = default;
        //! curvature at ATM total variance \f$ \theta > 0 \f$
        virtual Real operator()(Real theta) const = 0;
        /*! throws if the function, together with the given
            correlation, does not satisfy sufficient conditions
            for the absence of static arbitrage.
        */
        virtual void checkNoArbitrage(Real rho) const = 0;
    };

    //! Power-law curvature function
    /*! \f[
            \varphi(\theta) = \frac{\eta}{\theta^{\gamma}\,(1+\theta)^{1-\gamma}}
        \f]
        The surface is free of static arbitrage if
        \f$ \eta (1+|\rho|) \le 2 \f$ and \f$ 0 < \gamma \le 1/2 \f$
        (Gatheral and Jacquier, 2014, section 4).
    */
    class SsviPowerLawPhi : public SsviPhi {
      public:
        SsviPowerLawPhi(Real eta, Real gamma);
        Real operator()(Real theta) const override;
        void checkNoArbitrage(Real rho) const override;
        Real eta() const { return eta_; }
        Real gamma() const { return gamma_; }

      private:
        Real eta_, gamma_;
    };

    //! Heston-like curvature function
    /*! \f[
            \varphi(\theta) = \frac{1}{\lambda\theta}
                \left(1 - \frac{1-e^{-\lambda\theta}}{\lambda\theta}\right)
        \f]
        The surface is free of static arbitrage if
        \f$ \lambda \ge (1+|\rho|)/4 \f$
        (Gatheral and Jacquier, 2014, corollary 4.1).
    */
    class SsviHestonLikePhi : public SsviPhi {
      public:
        explicit SsviHestonLikePhi(Real lambda);
        Real operator()(Real theta) const override;
        void checkNoArbitrage(Real rho) const override;
        Real lambda() const { return lambda_; }

      private:
        Real lambda_;
    };

    //! SSVI Black volatility surface
    /*! Surface SVI parameterisation of Gatheral and Jacquier
        (<i>Arbitrage-free SVI volatility surfaces</i>, Quantitative
        Finance 14(1), 2014).  At log-moneyness \f$ k = \ln(K/F(t)) \f$
        the total implied variance is
        \f[
            w(k,t) = \frac{\theta_t}{2}\left(1 + \rho\varphi(\theta_t)k
                + \sqrt{(\varphi(\theta_t)k + \rho)^2 + 1 - \rho^2}\right)
        \f]
        where \f$ \theta_t \f$ is the ATM total variance, read from the
        passed term structure at the forward \f$ F(t) \f$ implied by the
        spot and the dividend and risk-free curves.

        Each slice is a raw SVI smile with parameters
        \f$ a = \theta(1-\rho^2)/2,\ b = \theta\varphi/2,\
            \sigma = \sqrt{1-\rho^2}/\varphi,\ \rho,\ m = -\rho/\varphi \f$
        and is returned by smileSection() as an SviSmileSection.

        The no-butterfly-arbitrage conditions on \f$ \rho \f$ and
        \f$ \varphi \f$ are checked at construction.  The surface is
        also free of calendar-spread arbitrage provided that
        \f$ \theta_t \f$ is non-decreasing in \f$ t \f$; this is the
        case, e.g., for a BlackVarianceCurve, which enforces it.

        Reference date, calendar, day counter and maximum date are
        taken from the ATM term structure.

        \test
        - each slice is checked against the SviSmileSection built from
          the mapped raw SVI parameters;
        - Durrleman's condition and monotonicity of the total variance
          in time are checked on a grid of strikes and maturities;
        - parameters violating the no-arbitrage conditions are checked
          to be rejected;
        - local volatilities obtained through LocalVolSurface are
          checked to be positive;
        - changes in the input quotes are checked to propagate.
    */
    class SsviBlackVolSurface : public BlackVarianceTermStructure {
      public:
        SsviBlackVolSurface(Handle<Quote> spot,
                            Handle<YieldTermStructure> dividendTS,
                            Handle<YieldTermStructure> riskFreeTS,
                            Handle<BlackVolTermStructure> atmVolatility,
                            Real rho,
                            ext::shared_ptr<SsviPhi> phi);

        //! \name TermStructure interface
        //@{
        const Date& referenceDate() const override;
        DayCounter dayCounter() const override;
        Date maxDate() const override;
        Calendar calendar() const override;
        Natural settlementDays() const override;
        //@}
        //! \name VolatilityTermStructure interface
        //@{
        BusinessDayConvention businessDayConvention() const override;
        Real minStrike() const override { return 0.0; }
        Real maxStrike() const override { return QL_MAX_REAL; }
        //@}
        //! \name BlackVolTermStructure interface
        //@{
        Real atmLevel(Time t) const override { return forward(t); }
        //@}
        //! \name Inspectors
        //@{
        //! forward \f$ F(t) \f$
        Real forward(Time t) const;
        //! ATM total variance \f$ \theta_t \f$
        Real theta(Time t) const;
        Real rho() const { return rho_; }
        const ext::shared_ptr<SsviPhi>& phi() const { return phi_; }
        /*! raw SVI parameters (a, b, sigma, rho, m) of the slice at
            time \f$ t > 0 \f$, in the order expected by SviSmileSection
        */
        std::vector<Real> sviParameters(Time t) const;
        //@}
        //! \name Visitability
        //@{
        void accept(AcyclicVisitor&) override;
        //@}

      protected:
        Real blackVarianceImpl(Time t, Real strike) const override;
        ext::shared_ptr<SmileSection> smileSectionImpl(Time t) const override;

      private:
        Handle<Quote> spot_;
        Handle<YieldTermStructure> dividendTS_, riskFreeTS_;
        Handle<BlackVolTermStructure> atmVolatility_;
        Real rho_;
        ext::shared_ptr<SsviPhi> phi_;
    };

}

#endif
